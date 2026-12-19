#include "fat12_core.h"
#include "mm_core.h"

#define FAT12_ATTR_VOLUME_ID 0x08u
#define FAT12_ATTR_DIRECTORY 0x10u
#define FAT12_ATTR_LONG_NAME 0x0Fu
#define FAT12_ENTRY_FREE 0x00u
#define FAT12_ENTRY_DELETED 0xE5u
#define FAT12_NAME_SLOTS 64u
#define FAT12_CLUSTER_FREE 0x000u
#define FAT12_CLUSTER_EOC 0xFFFu
#define FAT_CHAIN_END 0xffffffffu
#define FAT12_OPEN_FILE_CAP 16u
#define FAT12_WRITE_BUFFER_CAP 4096u

typedef struct {
    uint16_t bytes_per_sector;
    uint8_t sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t fat_count;
    uint16_t root_entry_count;
    uint32_t sectors_per_fat;
    uint32_t root_dir_lba;
    uint32_t root_dir_sectors;
} fat12_bpb_t;

typedef struct { uint32_t checkpoint, span, steps; } fat_chain_walk_t;

typedef struct {
    uint8_t used;
    uint8_t exec_pinned;
    uint32_t cluster;
    uint32_t size;
    uint32_t flags;
    uint32_t read_cluster, read_index;
    uint32_t entry_lba, entry_offset;
    fat_chain_walk_t read_walk;
    char path[FS_PATH_CAP];
} fat12_open_file_t;

struct fat12_volume {
    block_device_t* dev;
    fat12_bpb_t bpb;
    uint32_t cluster_count;
    uint32_t root_cluster;
    uint32_t first_fat_lba;
    uint32_t reserved_cluster;
    uint8_t fat_bits;
    uint8_t fat_mirrored, secondary_rw, write_failed, fsinfo_dirty;
    uint32_t fsinfo_sector, backup_fsinfo, free_clusters, next_free;
    char names[FAT12_NAME_SLOTS][FS_NAME_CAP];
    char cwd[FS_PATH_CAP];
    uint32_t cwd_cluster;
    fat12_open_file_t open_files[FAT12_OPEN_FILE_CAP];
};

static fat12_volume_t root_volume;
static fat12_volume_t* volume = &root_volume;
/* Root-only decoded FAT chain index plus bounded positive filename cache.
 * The backing FAT bytes live in reserved, write-through boot RAM.
 * All mutations invalidate these indexes before subsequent lookups. */
#define FAT12_DIR_CACHE_CAP 32u
typedef struct {
    uint32_t dir, cluster, size;
    uint8_t attr, valid;
    char name[FS_NAME_CAP];
} fat12_dir_cache_t;
static const uint8_t* root_ram_fat;
static uint16_t* root_cluster_index;
static uint8_t root_index_dirty;
static fat12_dir_cache_t* root_dir_cache;
static uint32_t root_dir_cursor;

static void fat12_rebuild_ram_index(void) {
    for (uint32_t cluster = 0u; cluster < root_volume.cluster_count + 2u; ++cluster) {
        uint32_t offset = cluster + cluster / 2u;
        uint16_t value = (uint16_t)(root_ram_fat[offset] | ((uint16_t)root_ram_fat[offset+1u] << 8));
        root_cluster_index[cluster] = (uint16_t)((cluster & 1u) ? value >> 4 : value & 0xfffu);
    }
    root_index_dirty = 0u;
}

int fat12_core_enable_ram_index(const uint8_t* fat, uint32_t bytes) {
    uint32_t count = root_volume.cluster_count + 2u;
    if (!fat || root_volume.fat_bits != 12u || count < 3u || count > 4087u ||
        ((count - 1u) + (count - 1u)/2u + 2u) > bytes) return FS_ERR_INVALID;
    root_cluster_index = kmalloc_core(count * sizeof(*root_cluster_index));
    if (!root_cluster_index) return FS_ERR_NO_SPACE;
    root_dir_cache = kmalloc_core(FAT12_DIR_CACHE_CAP * sizeof(*root_dir_cache));
    if (!root_dir_cache) {
        kfree_core(root_cluster_index);
        root_cluster_index = 0;
        return FS_ERR_NO_SPACE;
    }
    root_ram_fat = fat;
    fat12_core_invalidate_ram_index();
    fat12_rebuild_ram_index();
    return FS_OK;
}

void fat12_core_invalidate_ram_index(void) {
    root_index_dirty = 1u;
    root_dir_cursor = 0u;
    if (root_dir_cache)
        for (uint32_t i = 0u; i < FAT12_DIR_CACHE_CAP; ++i) root_dir_cache[i].valid = 0u;
}

/* VFS operations are serialized on the single CPU; scratch can be shared. */
static uint8_t g_fat12_sector[512];
static uint8_t g_fat12_work_sector[512];
static uint8_t g_fat12_write_buffer[FAT12_WRITE_BUFFER_CAP];

/* FAT12 files have unique nonzero first clusters while open for execution.
 * Match on media identity so alternate path spellings are protected too.
 */
static int fat12_exec_cluster_pinned(const block_device_t* dev, uint32_t cluster) {
    if (dev != volume->dev || !cluster) return 0;
    for (uint32_t i = 0u; i < FAT12_OPEN_FILE_CAP; ++i) {
        const fat12_open_file_t* open_file = &volume->open_files[i];
        if (open_file->used && open_file->exec_pinned && open_file->cluster == cluster) return 1;
    }
    return 0;
}

typedef struct {
    uint32_t lba;
    uint32_t offset;
} fat12_entry_ref_t;

static uint16_t fat12_le16(const uint8_t* p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t fat12_le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void fat12_put_le16(uint8_t* p, uint16_t value) {
    p[0] = (uint8_t)(value & 0xFFu);
    p[1] = (uint8_t)((value >> 8) & 0xFFu);
}

static void fat12_clear_names(void) {
    uint32_t i;

    for (i = 0u; i < FAT12_NAME_SLOTS; ++i) {
        volume->names[i][0] = '\0';
    }
}

static int fat12_streq(const char* a, const char* b) {
    while (*a != '\0' && *b != '\0') {
        if (*a != *b) {
            return 0;
        }
        ++a;
        ++b;
    }

    return (int)(*a == '\0' && *b == '\0');
}

static char fat12_lower(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }

    return c;
}

static int fat12_name_eq(const char* a, const char* b) {
    uint32_t i = 0u;

    while (a[i] != '\0' && b[i] != '\0') {
        if (fat12_lower(a[i]) != fat12_lower(b[i])) {
            break;
        }
        ++i;
    }

    if (a[i] == '\0' && b[i] == '\0') {
        return 1;
    }

    return 0; /* Never guess a long name from an unrelated short alias. */
}

static void fat12_copy_string(char* dst, uint32_t cap, const char* src) {
    uint32_t i = 0u;

    if (cap == 0u) {
        return;
    }

    while (src[i] != '\0' && (i + 1u) < cap) {
        dst[i] = src[i];
        ++i;
    }

    dst[i] = '\0';
}

static void fat12_copy_83_name(char* out, const uint8_t* entry) {
    uint32_t pos = 0u;
    uint32_t i;
    uint32_t end = 8u;

    while (end > 0u && entry[end - 1u] == ' ') {
        --end;
    }

    for (i = 0u; i < end && (pos + 1u) < FS_NAME_CAP; ++i) {
        out[pos++] = fat12_lower((char)entry[i]);
    }

    end = 11u;
    while (end > 8u && entry[end - 1u] == ' ') {
        --end;
    }

    if (end > 8u && (pos + 1u) < FS_NAME_CAP) {
        out[pos++] = '.';
        for (i = 8u; i < end && (pos + 1u) < FS_NAME_CAP; ++i) {
            out[pos++] = fat12_lower((char)entry[i]);
        }
    }

    out[pos] = '\0';
}

static void fat12_lfn_clear(char* name, uint8_t* valid) {
    if (name != 0) {
        name[0] = '\0';
    }
    if (valid != 0) {
        *valid = 0u;
    }
}

static void fat12_lfn_copy_char(char* out, uint32_t pos, uint16_t value) {
    if (out == 0 || pos + 1u >= FS_NAME_CAP) {
        return;
    }

    if (value == 0x0000u) {
        out[pos] = '\0';
        return;
    }

    if (value == 0xFFFFu) {
        return;
    }

    if (value < 0x80u) {
        out[pos] = (char)value;
        if (out[pos + 1u] == '\0') {
            return;
        }
        return;
    }

    out[pos] = '?';
}

static void fat12_lfn_read_entry(char* name, uint8_t* valid, const uint8_t* entry) {
    static const uint8_t offsets[13] = {
        1u, 3u, 5u, 7u, 9u,
        14u, 16u, 18u, 20u, 22u, 24u,
        28u, 30u
    };
    uint8_t seq;
    uint32_t base;
    uint32_t i;

    if (name == 0 || valid == 0 || entry == 0) {
        return;
    }

    seq = (uint8_t)(entry[0] & 0x1Fu);
    if (seq == 0u) {
        fat12_lfn_clear(name, valid);
        return;
    }

    if ((entry[0] & 0x40u) != 0u) {
        for (i = 0u; i < FS_NAME_CAP; ++i) {
            name[i] = '\0';
        }
        *valid = 1u;
    } else if (*valid == 0u) {
        return;
    }

    base = ((uint32_t)seq - 1u) * 13u;
    if (base >= FS_NAME_CAP) {
        return;
    }

    for (i = 0u; i < 13u && base + i + 1u < FS_NAME_CAP; ++i) {
        uint16_t ch = fat12_le16(entry + offsets[i]);
        fat12_lfn_copy_char(name, base + i, ch);
        if (ch == 0x0000u) {
            break;
        }
    }
}

static void fat12_copy_display_name(char* out, const uint8_t* entry, const char* lfn, uint8_t lfn_valid) {
    if (lfn_valid != 0u && lfn != 0 && lfn[0] != '\0') {
        fat12_copy_string(out, FS_NAME_CAP, lfn);
        return;
    }

    fat12_copy_83_name(out, entry);
}

static int fat12_parse_bpb(const uint8_t* sector, fat12_bpb_t* out) {
    uint16_t total16;
    uint32_t total32;

    out->bytes_per_sector = fat12_le16(sector + 11u);
    out->sectors_per_cluster = sector[13u];
    out->reserved_sectors = fat12_le16(sector + 14u);
    out->fat_count = sector[16u];
    out->root_entry_count = fat12_le16(sector + 17u);
    total16 = fat12_le16(sector + 19u);
    total32 = fat12_le32(sector + 32u);
    out->sectors_per_fat = fat12_le16(sector + 22u);

    if (out->bytes_per_sector != 512u ||
        out->sectors_per_cluster == 0u ||
        out->reserved_sectors == 0u ||
        out->fat_count == 0u ||
        out->root_entry_count == 0u ||
        out->sectors_per_fat == 0u ||
        (total16 == 0u && total32 == 0u)) {
        return FS_ERR_INVALID;
    }

    out->root_dir_lba = (uint32_t)out->reserved_sectors + ((uint32_t)out->fat_count * (uint32_t)out->sectors_per_fat);
    out->root_dir_sectors = (((uint32_t)out->root_entry_count * 32u) + 511u) / 512u;
    return FS_OK;
}

static uint8_t* fat12_image_sector(uint8_t* image, uint32_t image_size, uint32_t lba) {
    uint32_t offset = lba * 512u;

    if (image == 0 || offset >= image_size || 512u > (image_size - offset)) {
        return 0;
    }

    return image + offset;
}

static uint32_t fat12_image_cluster_to_lba(const fat12_bpb_t* bpb, uint32_t cluster) {
    if (cluster < 2u) {
        return bpb->root_dir_lba;
    }

    return bpb->root_dir_lba + bpb->root_dir_sectors + (cluster - 2u) * (uint32_t)bpb->sectors_per_cluster;
}

static uint32_t fat12_image_total_sectors(const uint8_t* image) {
    uint16_t total16 = fat12_le16(image + 19u);
    uint32_t total32 = fat12_le32(image + 32u);

    return (total16 != 0u) ? (uint32_t)total16 : total32;
}

static uint32_t fat12_image_total_clusters(const fat12_bpb_t* bpb, const uint8_t* image) {
    uint32_t total_sectors = fat12_image_total_sectors(image);
    uint32_t data_lba = bpb->root_dir_lba + bpb->root_dir_sectors;

    if (total_sectors <= data_lba || bpb->sectors_per_cluster == 0u) {
        return 0u;
    }

    return (total_sectors - data_lba) / (uint32_t)bpb->sectors_per_cluster;
}

static uint16_t fat12_image_get_fat_entry(uint8_t* image, const fat12_bpb_t* bpb, uint32_t cluster) {
    uint32_t fat_offset = cluster + (cluster / 2u);
    uint8_t* fat = image + ((uint32_t)bpb->reserved_sectors * 512u);
    uint16_t value = (uint16_t)(fat[fat_offset] | ((uint16_t)fat[fat_offset + 1u] << 8));

    if ((cluster & 1u) != 0u) {
        value >>= 4;
    } else {
        value &= 0x0FFFu;
    }

    return value;
}

static void fat12_image_set_fat_entry(uint8_t* image, const fat12_bpb_t* bpb, uint32_t cluster, uint16_t value) {
    uint32_t fat_index;
    uint32_t fat_offset = cluster + (cluster / 2u);

    for (fat_index = 0u; fat_index < (uint32_t)bpb->fat_count; ++fat_index) {
        uint8_t* fat = image + (((uint32_t)bpb->reserved_sectors +
            fat_index * (uint32_t)bpb->sectors_per_fat) * 512u);

        if ((cluster & 1u) != 0u) {
            fat[fat_offset] = (uint8_t)((fat[fat_offset] & 0x0Fu) | ((value << 4) & 0xF0u));
            fat[fat_offset + 1u] = (uint8_t)((value >> 4) & 0xFFu);
        } else {
            fat[fat_offset] = (uint8_t)(value & 0xFFu);
            fat[fat_offset + 1u] = (uint8_t)((fat[fat_offset + 1u] & 0xF0u) | ((value >> 8) & 0x0Fu));
        }
    }
}

static int fat12_make_83_dir_name(const char* name, uint8_t out[11]) {
    uint32_t i;
    uint32_t len = 0u;

    if (name == 0 || name[0] == '\0') {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < 11u; ++i) {
        out[i] = ' ';
    }

    while (name[len] != '\0') {
        char c = name[len];

        if (c == '/' || c == '.' || len >= 8u) {
            return FS_ERR_INVALID;
        }

        if (c >= 'a' && c <= 'z') {
            c = (char)(c - ('a' - 'A'));
        }

        out[len] = (uint8_t)c;
        ++len;
    }

    return FS_OK;
}

static int fat12_make_83_file_name(const char* name, uint8_t out[11]) {
    uint32_t i;
    uint32_t pos = 0u;
    uint32_t base_len = 0u;
    uint32_t ext_len = 0u;
    uint8_t in_ext = 0u;

    if (name == 0 || name[0] == '\0' || name[0] == '.') {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < 11u; ++i) {
        out[i] = ' ';
    }

    while (name[pos] != '\0') {
        char c = name[pos++];

        if (c == '/') {
            return FS_ERR_INVALID;
        }

        if (c == '.') {
            if (in_ext != 0u || base_len == 0u || name[pos] == '\0') {
                return FS_ERR_INVALID;
            }
            in_ext = 1u;
            continue;
        }

        if (c >= 'a' && c <= 'z') {
            c = (char)(c - ('a' - 'A'));
        }

        if (in_ext == 0u) {
            if (base_len >= 8u) {
                return FS_ERR_INVALID;
            }
            out[base_len++] = (uint8_t)c;
        } else {
            if (ext_len >= 3u) {
                return FS_ERR_INVALID;
            }
            out[8u + ext_len++] = (uint8_t)c;
        }
    }

    return (base_len == 0u) ? FS_ERR_INVALID : FS_OK;
}

static int fat12_split_create_path(const char* path, char* parent, char* name) {
    uint32_t len = 0u;
    uint32_t slash = 0u;
    uint32_t i;
    uint32_t out = 0u;

    if (path == 0 || path[0] != '/') {
        return FS_ERR_INVALID;
    }

    while (path[len] != '\0') {
        if (len + 1u >= FS_PATH_CAP) {
            return FS_ERR_INVALID;
        }
        if (path[len] == '/') {
            slash = len;
        }
        ++len;
    }

    if (len <= 1u || slash == len - 1u) {
        return FS_ERR_INVALID;
    }

    if (slash == 0u) {
        parent[0] = '/';
        parent[1] = '\0';
    } else {
        for (i = 0u; i < slash && i + 1u < FS_PATH_CAP; ++i) {
            parent[i] = path[i];
        }
        parent[i] = '\0';
    }

    for (i = slash + 1u; i < len; ++i) {
        if (out + 1u >= FS_NAME_CAP) {
            return FS_ERR_INVALID;
        }
        name[out++] = path[i];
    }
    name[out] = '\0';

    return FS_OK;
}

static int fat12_image_find_in_dir(uint8_t* image, uint32_t image_size, const fat12_bpb_t* bpb,
                                   uint32_t dir_cluster, const uint8_t name83[11],
                                   uint32_t* out_cluster, uint8_t* out_attr) {
    uint32_t current_cluster = dir_cluster;

    if (dir_cluster == 0u) {
        uint32_t sector_index;
        uint32_t entry_index;

        for (sector_index = 0u; sector_index < bpb->root_dir_sectors; ++sector_index) {
            uint8_t* sector = fat12_image_sector(image, image_size, bpb->root_dir_lba + sector_index);
            if (sector == 0) {
                return FS_ERR_INVALID;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t* entry = sector + entry_index * 32u;
                uint32_t i;
                uint8_t first = entry[0];
                uint8_t attr = entry[11];
                uint8_t same = 1u;

                if (first == FAT12_ENTRY_FREE) {
                    return FS_ERR_NOT_FOUND;
                }

                if (first == FAT12_ENTRY_DELETED || (attr & FAT12_ATTR_VOLUME_ID) != 0u) {
                    continue;
                }

                for (i = 0u; i < 11u; ++i) {
                    if (entry[i] != name83[i]) {
                        same = 0u;
                        break;
                    }
                }

                if (same != 0u) {
                    if (out_cluster != 0) {
                        *out_cluster = fat12_le16(entry + 26u);
                    }
                    if (out_attr != 0) {
                        *out_attr = attr;
                    }
                    return FS_OK;
                }
            }
        }

        return FS_ERR_NOT_FOUND;
    }

    while (current_cluster < 0xFF8u) {
        uint32_t sector_idx;
        uint32_t base_lba = fat12_image_cluster_to_lba(bpb, current_cluster);

        for (sector_idx = 0u; sector_idx < bpb->sectors_per_cluster; ++sector_idx) {
            uint8_t* sector = fat12_image_sector(image, image_size, base_lba + sector_idx);
            uint32_t entry_index;
            if (sector == 0) {
                return FS_ERR_INVALID;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t* entry = sector + entry_index * 32u;
                uint32_t i;
                uint8_t first = entry[0];
                uint8_t attr = entry[11];
                uint8_t same = 1u;

                if (first == FAT12_ENTRY_FREE) {
                    return FS_ERR_NOT_FOUND;
                }

                if (first == FAT12_ENTRY_DELETED || (attr & FAT12_ATTR_VOLUME_ID) != 0u) {
                    continue;
                }

                for (i = 0u; i < 11u; ++i) {
                    if (entry[i] != name83[i]) {
                        same = 0u;
                        break;
                    }
                }

                if (same != 0u) {
                    if (out_cluster != 0) {
                        *out_cluster = fat12_le16(entry + 26u);
                    }
                    if (out_attr != 0) {
                        *out_attr = attr;
                    }
                    return FS_OK;
                }
            }
        }

        current_cluster = fat12_image_get_fat_entry(image, bpb, current_cluster);
    }

    return FS_ERR_NOT_FOUND;
}

static int fat12_image_resolve_dir(uint8_t* image, uint32_t image_size, const fat12_bpb_t* bpb,
                                   const char* path, uint32_t* out_cluster) {
    uint32_t current_cluster = 0u;
    const char* cursor = path;
    char component[FS_NAME_CAP];

    if (path == 0 || path[0] != '/') {
        return FS_ERR_INVALID;
    }

    while (*cursor == '/') {
        ++cursor;
    }

    while (*cursor != '\0') {
        uint32_t len = 0u;
        uint8_t name83[11];
        uint32_t next_cluster = 0u;
        uint8_t attr = 0u;
        int rc;

        while (*cursor != '\0' && *cursor != '/') {
            if (len + 1u >= FS_NAME_CAP) {
                return FS_ERR_INVALID;
            }
            component[len++] = *cursor++;
        }
        component[len] = '\0';
        while (*cursor == '/') {
            ++cursor;
        }

        if (len == 0u) {
            continue;
        }

        rc = fat12_make_83_dir_name(component, name83);
        if (rc != FS_OK) {
            return rc;
        }

        rc = fat12_image_find_in_dir(image, image_size, bpb, current_cluster, name83, &next_cluster, &attr);
        if (rc != FS_OK) {
            return rc;
        }

        if ((attr & FAT12_ATTR_DIRECTORY) == 0u) {
            return FS_ERR_NOT_DIR;
        }

        current_cluster = next_cluster;
    }

    if (out_cluster != 0) {
        *out_cluster = current_cluster;
    }
    return FS_OK;
}

static uint8_t* fat12_image_find_free_entry(uint8_t* image, uint32_t image_size, const fat12_bpb_t* bpb,
                                            uint32_t dir_cluster) {
    uint32_t current_cluster = dir_cluster;

    if (dir_cluster == 0u) {
        uint32_t sector_index;
        uint32_t entry_index;

        for (sector_index = 0u; sector_index < bpb->root_dir_sectors; ++sector_index) {
            uint8_t* sector = fat12_image_sector(image, image_size, bpb->root_dir_lba + sector_index);
            if (sector == 0) {
                return 0;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t* entry = sector + entry_index * 32u;
                if (entry[0] == FAT12_ENTRY_FREE || entry[0] == FAT12_ENTRY_DELETED) {
                    return entry;
                }
            }
        }

        return 0;
    }

    while (current_cluster < 0xFF8u) {
        uint32_t sector_idx;
        uint32_t base_lba = fat12_image_cluster_to_lba(bpb, current_cluster);

        for (sector_idx = 0u; sector_idx < bpb->sectors_per_cluster; ++sector_idx) {
            uint8_t* sector = fat12_image_sector(image, image_size, base_lba + sector_idx);
            uint32_t entry_index;
            if (sector == 0) {
                return 0;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t* entry = sector + entry_index * 32u;
                if (entry[0] == FAT12_ENTRY_FREE || entry[0] == FAT12_ENTRY_DELETED) {
                    return entry;
                }
            }
        }

        current_cluster = fat12_image_get_fat_entry(image, bpb, current_cluster);
    }

    return 0;
}

static uint32_t fat12_image_alloc_cluster(uint8_t* image, uint32_t image_size, const fat12_bpb_t* bpb) {
    uint32_t total_clusters = fat12_image_total_clusters(bpb, image);
    uint32_t cluster;

    for (cluster = 2u; cluster < (total_clusters + 2u); ++cluster) {
        if (fat12_image_get_fat_entry(image, bpb, cluster) == FAT12_CLUSTER_FREE) {
            uint32_t lba = fat12_image_cluster_to_lba(bpb, cluster);
            uint32_t sector_idx;

            fat12_image_set_fat_entry(image, bpb, cluster, FAT12_CLUSTER_EOC);
            for (sector_idx = 0u; sector_idx < bpb->sectors_per_cluster; ++sector_idx) {
                uint8_t* sector = fat12_image_sector(image, image_size, lba + sector_idx);
                uint32_t i;
                if (sector == 0) {
                    return 0u;
                }
                for (i = 0u; i < 512u; ++i) {
                    sector[i] = 0u;
                }
            }
            return cluster;
        }
    }

    return 0u;
}

static void fat12_image_free_cluster_chain(uint8_t* image, const fat12_bpb_t* bpb, uint32_t cluster) {
    while (cluster >= 2u && cluster < 0xFF8u) {
        uint32_t next = fat12_image_get_fat_entry(image, bpb, cluster);
        fat12_image_set_fat_entry(image, bpb, cluster, FAT12_CLUSTER_FREE);
        cluster = next;
    }
}

static void fat12_image_write_dir_entry(uint8_t* entry, const uint8_t name83[11], uint8_t attr, uint16_t cluster, uint32_t size) {
    uint32_t i;

    for (i = 0u; i < 32u; ++i) {
        entry[i] = 0u;
    }
    for (i = 0u; i < 11u; ++i) {
        entry[i] = name83[i];
    }
    entry[11] = attr;
    fat12_put_le16(entry + 26u, cluster);
    entry[28] = (uint8_t)(size & 0xFFu);
    entry[29] = (uint8_t)((size >> 8) & 0xFFu);
    entry[30] = (uint8_t)((size >> 16) & 0xFFu);
    entry[31] = (uint8_t)((size >> 24) & 0xFFu);
}

static uint32_t fat12_dev_total_clusters(const fat12_bpb_t* bpb, block_device_t* dev) {
    uint32_t data_lba;

    if (bpb == 0 || dev == 0 || bpb->sectors_per_cluster == 0u) {
        return 0u;
    }

    if (volume->dev == dev && volume->fat_bits == 12u) return volume->cluster_count;
    data_lba = bpb->root_dir_lba + bpb->root_dir_sectors;
    if (dev->sector_count <= data_lba) {
        return 0u;
    }

    return (dev->sector_count - data_lba) / (uint32_t)bpb->sectors_per_cluster;
}

static int fat12_dev_get_fat_entry(block_device_t* dev, const fat12_bpb_t* bpb, uint32_t cluster, uint16_t* out_value) {
    uint32_t offset;
    uint32_t sector;
    uint32_t byte_offset;
    uint16_t value;
    int rc;

    if (dev == 0 || bpb == 0 || out_value == 0) {
        return FS_ERR_INVALID;
    }

    offset = cluster + (cluster / 2u);
    sector = (uint32_t)bpb->reserved_sectors + (offset / 512u);
    byte_offset = offset % 512u;

    rc = block_core_read(dev, sector, 1u, g_fat12_work_sector);
    if (rc != FS_OK) {
        return rc;
    }

    value = g_fat12_work_sector[byte_offset];
    if (byte_offset == 511u) {
        rc = block_core_read(dev, sector + 1u, 1u, g_fat12_work_sector);
        if (rc != FS_OK) {
            return rc;
        }
        value |= ((uint16_t)g_fat12_work_sector[0] << 8);
    } else {
        value |= ((uint16_t)g_fat12_work_sector[byte_offset + 1u] << 8);
    }

    if ((cluster & 1u) != 0u) {
        value >>= 4;
    } else {
        value &= 0x0FFFu;
    }

    *out_value = value;
    return FS_OK;
}

static int fat12_dev_set_fat_entry(block_device_t* dev, const fat12_bpb_t* bpb, uint32_t cluster, uint16_t value) {
    uint32_t fat_index;
    uint32_t fat_offset;

    if (dev == 0 || bpb == 0) {
        return FS_ERR_INVALID;
    }

    fat_offset = cluster + (cluster / 2u);
    value &= 0x0FFFu;

    for (fat_index = 0u; fat_index < (uint32_t)bpb->fat_count; ++fat_index) {
        uint32_t sector = (uint32_t)bpb->reserved_sectors + fat_index * (uint32_t)bpb->sectors_per_fat + (fat_offset / 512u);
        uint32_t byte_offset = fat_offset % 512u;
        int rc = block_core_read(dev, sector, 1u, g_fat12_work_sector);
        if (rc != FS_OK) {
            return rc;
        }

        if ((cluster & 1u) != 0u) {
            g_fat12_work_sector[byte_offset] = (uint8_t)((g_fat12_work_sector[byte_offset] & 0x0Fu) | ((value << 4) & 0xF0u));
            if (byte_offset == 511u) {
                rc = block_core_write(dev, sector, 1u, g_fat12_work_sector);
                if (rc != FS_OK) {
                    return rc;
                }
                rc = block_core_read(dev, sector + 1u, 1u, g_fat12_work_sector);
                if (rc != FS_OK) {
                    return rc;
                }
                g_fat12_work_sector[0] = (uint8_t)((value >> 4) & 0xFFu);
                rc = block_core_write(dev, sector + 1u, 1u, g_fat12_work_sector);
            } else {
                g_fat12_work_sector[byte_offset + 1u] = (uint8_t)((value >> 4) & 0xFFu);
                rc = block_core_write(dev, sector, 1u, g_fat12_work_sector);
            }
        } else {
            g_fat12_work_sector[byte_offset] = (uint8_t)(value & 0xFFu);
            if (byte_offset == 511u) {
                rc = block_core_write(dev, sector, 1u, g_fat12_work_sector);
                if (rc != FS_OK) {
                    return rc;
                }
                rc = block_core_read(dev, sector + 1u, 1u, g_fat12_work_sector);
                if (rc != FS_OK) {
                    return rc;
                }
                g_fat12_work_sector[0] = (uint8_t)((g_fat12_work_sector[0] & 0xF0u) | ((value >> 8) & 0x0Fu));
                rc = block_core_write(dev, sector + 1u, 1u, g_fat12_work_sector);
            } else {
                g_fat12_work_sector[byte_offset + 1u] =
                    (uint8_t)((g_fat12_work_sector[byte_offset + 1u] & 0xF0u) | ((value >> 8) & 0x0Fu));
                rc = block_core_write(dev, sector, 1u, g_fat12_work_sector);
            }
        }

        if (rc != FS_OK) {
            return rc;
        }
    }

    return FS_OK;
}

static int fat12_dev_find_entry(block_device_t* dev, const fat12_bpb_t* bpb, uint32_t dir_cluster,
                                const uint8_t name83[11], uint32_t* out_cluster, uint8_t* out_attr,
                                fat12_entry_ref_t* out_ref) {
    uint32_t current_cluster = dir_cluster;
    int rc;

    if (dev == 0 || bpb == 0 || name83 == 0) {
        return FS_ERR_INVALID;
    }

    if (dir_cluster == 0u) {
        uint32_t sector_index;
        uint32_t entry_index;

        for (sector_index = 0u; sector_index < bpb->root_dir_sectors; ++sector_index) {
            uint32_t lba = bpb->root_dir_lba + sector_index;
            rc = block_core_read(dev, lba, 1u, g_fat12_work_sector);
            if (rc != FS_OK) {
                return rc;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t* entry = g_fat12_work_sector + entry_index * 32u;
                uint8_t first = entry[0];
                uint8_t attr = entry[11];
                uint8_t same = 1u;
                uint32_t i;

                if (first == FAT12_ENTRY_FREE) {
                    return FS_ERR_NOT_FOUND;
                }
                if (first == FAT12_ENTRY_DELETED || (attr & FAT12_ATTR_VOLUME_ID) != 0u || attr == FAT12_ATTR_LONG_NAME) {
                    continue;
                }

                for (i = 0u; i < 11u; ++i) {
                    if (entry[i] != name83[i]) {
                        same = 0u;
                        break;
                    }
                }

                if (same != 0u) {
                    if (out_cluster != 0) {
                        *out_cluster = fat12_le16(entry + 26u);
                    }
                    if (out_attr != 0) {
                        *out_attr = attr;
                    }
                    if (out_ref != 0) {
                        out_ref->lba = lba;
                        out_ref->offset = entry_index * 32u;
                    }
                    return FS_OK;
                }
            }
        }

        return FS_ERR_NOT_FOUND;
    }

    while (current_cluster < 0xFF8u) {
        uint32_t sector_idx;
        uint32_t base_lba = fat12_image_cluster_to_lba(bpb, current_cluster);

        for (sector_idx = 0u; sector_idx < bpb->sectors_per_cluster; ++sector_idx) {
            uint32_t lba = base_lba + sector_idx;
            uint32_t entry_index;
            rc = block_core_read(dev, lba, 1u, g_fat12_work_sector);
            if (rc != FS_OK) {
                return rc;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t* entry = g_fat12_work_sector + entry_index * 32u;
                uint8_t first = entry[0];
                uint8_t attr = entry[11];
                uint8_t same = 1u;
                uint32_t i;

                if (first == FAT12_ENTRY_FREE) {
                    return FS_ERR_NOT_FOUND;
                }
                if (first == FAT12_ENTRY_DELETED || (attr & FAT12_ATTR_VOLUME_ID) != 0u || attr == FAT12_ATTR_LONG_NAME) {
                    continue;
                }

                for (i = 0u; i < 11u; ++i) {
                    if (entry[i] != name83[i]) {
                        same = 0u;
                        break;
                    }
                }

                if (same != 0u) {
                    if (out_cluster != 0) {
                        *out_cluster = fat12_le16(entry + 26u);
                    }
                    if (out_attr != 0) {
                        *out_attr = attr;
                    }
                    if (out_ref != 0) {
                        out_ref->lba = lba;
                        out_ref->offset = entry_index * 32u;
                    }
                    return FS_OK;
                }
            }
        }

        {
            uint16_t next_cluster = FAT12_CLUSTER_EOC;
            rc = fat12_dev_get_fat_entry(dev, bpb, current_cluster, &next_cluster);
            if (rc != FS_OK) {
                return rc;
            }
            current_cluster = next_cluster;
        }
    }

    return FS_ERR_NOT_FOUND;
}

static int fat12_dev_resolve_dir(block_device_t* dev, const fat12_bpb_t* bpb, const char* path, uint32_t* out_cluster) {
    uint32_t current_cluster = 0u;
    const char* cursor = path;
    char component[FS_NAME_CAP];

    if (dev == 0 || bpb == 0 || path == 0 || path[0] != '/') {
        return FS_ERR_INVALID;
    }

    while (*cursor == '/') {
        ++cursor;
    }

    while (*cursor != '\0') {
        uint32_t len = 0u;
        uint8_t name83[11];
        uint32_t next_cluster = 0u;
        uint8_t attr = 0u;
        int rc;

        while (*cursor != '\0' && *cursor != '/') {
            if (len + 1u >= FS_NAME_CAP) {
                return FS_ERR_INVALID;
            }
            component[len++] = *cursor++;
        }
        component[len] = '\0';
        while (*cursor == '/') {
            ++cursor;
        }
        if (len == 0u) {
            continue;
        }

        rc = fat12_make_83_dir_name(component, name83);
        if (rc != FS_OK) {
            return rc;
        }

        rc = fat12_dev_find_entry(dev, bpb, current_cluster, name83, &next_cluster, &attr, 0);
        if (rc != FS_OK) {
            return rc;
        }
        if ((attr & FAT12_ATTR_DIRECTORY) == 0u) {
            return FS_ERR_NOT_DIR;
        }
        current_cluster = next_cluster;
    }

    if (out_cluster != 0) {
        *out_cluster = current_cluster;
    }
    return FS_OK;
}

static int fat12_dev_find_free_entry(block_device_t* dev, const fat12_bpb_t* bpb, uint32_t dir_cluster,
                                     fat12_entry_ref_t* out_ref) {
    uint32_t current_cluster = dir_cluster;
    int rc;

    if (dev == 0 || bpb == 0 || out_ref == 0) {
        return FS_ERR_INVALID;
    }

    if (dir_cluster == 0u) {
        uint32_t sector_index;
        uint32_t entry_index;
        for (sector_index = 0u; sector_index < bpb->root_dir_sectors; ++sector_index) {
            uint32_t lba = bpb->root_dir_lba + sector_index;
            rc = block_core_read(dev, lba, 1u, g_fat12_work_sector);
            if (rc != FS_OK) {
                return rc;
            }
            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t first = g_fat12_work_sector[entry_index * 32u];
                if (first == FAT12_ENTRY_FREE || first == FAT12_ENTRY_DELETED) {
                    out_ref->lba = lba;
                    out_ref->offset = entry_index * 32u;
                    return FS_OK;
                }
            }
        }
        return FS_ERR_NO_SPACE;
    }

    while (current_cluster < 0xFF8u) {
        uint32_t sector_idx;
        uint32_t base_lba = fat12_image_cluster_to_lba(bpb, current_cluster);
        for (sector_idx = 0u; sector_idx < bpb->sectors_per_cluster; ++sector_idx) {
            uint32_t lba = base_lba + sector_idx;
            uint32_t entry_index;
            rc = block_core_read(dev, lba, 1u, g_fat12_work_sector);
            if (rc != FS_OK) {
                return rc;
            }
            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t first = g_fat12_work_sector[entry_index * 32u];
                if (first == FAT12_ENTRY_FREE || first == FAT12_ENTRY_DELETED) {
                    out_ref->lba = lba;
                    out_ref->offset = entry_index * 32u;
                    return FS_OK;
                }
            }
        }
        {
            uint16_t next_cluster = FAT12_CLUSTER_EOC;
            rc = fat12_dev_get_fat_entry(dev, bpb, current_cluster, &next_cluster);
            if (rc != FS_OK) {
                return rc;
            }
            current_cluster = next_cluster;
        }
    }

    return FS_ERR_NO_SPACE;
}

static int fat12_dev_write_entry(block_device_t* dev, const fat12_entry_ref_t* ref, const uint8_t name83[11],
                                 uint8_t attr, uint16_t cluster, uint32_t size) {
    int rc;

    if (dev == 0 || ref == 0 || name83 == 0 || ref->offset > 480u) {
        return FS_ERR_INVALID;
    }

    rc = block_core_read(dev, ref->lba, 1u, g_fat12_work_sector);
    if (rc != FS_OK) {
        return rc;
    }
    fat12_image_write_dir_entry(g_fat12_work_sector + ref->offset, name83, attr, cluster, size);
    return block_core_write(dev, ref->lba, 1u, g_fat12_work_sector);
}

static int fat12_dev_zero_sector(block_device_t* dev, uint32_t lba) {
    uint32_t i;

    if (dev == 0) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < 512u; ++i) {
        g_fat12_work_sector[i] = 0u;
    }
    return block_core_write(dev, lba, 1u, g_fat12_work_sector);
}

static uint32_t fat12_dev_alloc_cluster(block_device_t* dev, const fat12_bpb_t* bpb) {
    uint32_t total_clusters = fat12_dev_total_clusters(bpb, dev);
    uint32_t cluster;

    for (cluster = 2u; cluster < total_clusters + 2u; ++cluster) {
        uint16_t value = FAT12_CLUSTER_EOC;
        int rc = fat12_dev_get_fat_entry(dev, bpb, cluster, &value);
        if (rc != FS_OK) {
            return 0u;
        }

        if (value == FAT12_CLUSTER_FREE) {
            uint32_t lba = fat12_image_cluster_to_lba(bpb, cluster);
            uint32_t sector_idx;
            rc = fat12_dev_set_fat_entry(dev, bpb, cluster, FAT12_CLUSTER_EOC);
            if (rc != FS_OK) {
                return 0u;
            }
            for (sector_idx = 0u; sector_idx < bpb->sectors_per_cluster; ++sector_idx) {
                rc = fat12_dev_zero_sector(dev, lba + sector_idx);
                if (rc != FS_OK) {
                    (void)fat12_dev_set_fat_entry(dev, bpb, cluster, FAT12_CLUSTER_FREE);
                    return 0u;
                }
            }
            return cluster;
        }
    }

    return 0u;
}

static int fat12_dev_free_cluster_chain(block_device_t* dev, const fat12_bpb_t* bpb, uint32_t cluster) {
    while (cluster >= 2u && cluster < 0xFF8u) {
        uint16_t next = FAT12_CLUSTER_EOC;
        int rc = fat12_dev_get_fat_entry(dev, bpb, cluster, &next);
        if (rc != FS_OK) {
            return rc;
        }
        rc = fat12_dev_set_fat_entry(dev, bpb, cluster, FAT12_CLUSTER_FREE);
        if (rc != FS_OK) {
            return rc;
        }
        cluster = next;
    }

    return FS_OK;
}

int fat12_core_create_dir_on_device(block_device_t* dev, const char* path) {
    fat12_bpb_t bpb;
    char parent_path[FS_PATH_CAP];
    char leaf_name[FS_NAME_CAP];
    uint8_t leaf83[11];
    uint8_t dot83[11] = {'.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
    uint8_t dotdot83[11] = {'.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
    uint32_t parent_cluster = 0u;
    uint32_t new_cluster;
    uint8_t attr = 0u;
    fat12_entry_ref_t parent_ref;
    int rc;

    if (dev == 0 || path == 0) {
        return FS_ERR_INVALID;
    }

    rc = block_core_read(dev, 0u, 1u, g_fat12_work_sector);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_parse_bpb(g_fat12_work_sector, &bpb);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_split_create_path(path, parent_path, leaf_name);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_make_83_dir_name(leaf_name, leaf83);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_dev_resolve_dir(dev, &bpb, parent_path, &parent_cluster);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_dev_find_entry(dev, &bpb, parent_cluster, leaf83, 0, &attr, 0);
    if (rc == FS_OK) {
        return ((attr & FAT12_ATTR_DIRECTORY) != 0u) ? FS_OK : FS_ERR_EXISTS;
    }
    if (rc != FS_ERR_NOT_FOUND) {
        return rc;
    }
    rc = fat12_dev_find_free_entry(dev, &bpb, parent_cluster, &parent_ref);
    if (rc != FS_OK) {
        return rc;
    }

    new_cluster = fat12_dev_alloc_cluster(dev, &bpb);
    if (new_cluster == 0u) {
        return FS_ERR_NO_SPACE;
    }
    rc = fat12_dev_write_entry(dev, &parent_ref, leaf83, FAT12_ATTR_DIRECTORY, (uint16_t)new_cluster, 0u);
    if (rc != FS_OK) {
        (void)fat12_dev_free_cluster_chain(dev, &bpb, new_cluster);
        return rc;
    }

    {
        fat12_entry_ref_t dot_ref;
        dot_ref.lba = fat12_image_cluster_to_lba(&bpb, new_cluster);
        dot_ref.offset = 0u;
        rc = fat12_dev_write_entry(dev, &dot_ref, dot83, FAT12_ATTR_DIRECTORY, (uint16_t)new_cluster, 0u);
        if (rc != FS_OK) {
            return rc;
        }
        dot_ref.offset = 32u;
        rc = fat12_dev_write_entry(dev, &dot_ref, dotdot83, FAT12_ATTR_DIRECTORY, (uint16_t)parent_cluster, 0u);
        if (rc != FS_OK) {
            return rc;
        }
    }

    return FS_OK;
}

int fat12_core_write_file_on_device(block_device_t* dev, const char* path, const char* data, uint32_t size) {
    fat12_bpb_t bpb;
    char parent_path[FS_PATH_CAP];
    char leaf_name[FS_NAME_CAP];
    uint8_t leaf83[11];
    uint32_t parent_cluster = 0u;
    uint32_t first_cluster = 0u;
    uint32_t prev_cluster = 0u;
    uint32_t old_cluster = 0u;
    uint32_t written = 0u;
    uint8_t attr = 0u;
    fat12_entry_ref_t entry_ref;
    int have_entry = 0;
    int rc;

    if (dev == 0 || path == 0 || (data == 0 && size != 0u)) {
        return FS_ERR_INVALID;
    }

    rc = block_core_read(dev, 0u, 1u, g_fat12_work_sector);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_parse_bpb(g_fat12_work_sector, &bpb);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_split_create_path(path, parent_path, leaf_name);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_make_83_file_name(leaf_name, leaf83);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_dev_resolve_dir(dev, &bpb, parent_path, &parent_cluster);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_dev_find_entry(dev, &bpb, parent_cluster, leaf83, &old_cluster, &attr, &entry_ref);
    if (rc == FS_OK) {
        if ((attr & FAT12_ATTR_DIRECTORY) != 0u) {
            return FS_ERR_EXISTS;
        }
        if (fat12_exec_cluster_pinned(dev, old_cluster)) return FS_ERR_ACCESS;
        have_entry = 1;
        if (old_cluster != 0u) {
            rc = fat12_dev_free_cluster_chain(dev, &bpb, old_cluster);
            if (rc != FS_OK) {
                return rc;
            }
        }
    } else if (rc == FS_ERR_NOT_FOUND) {
        rc = fat12_dev_find_free_entry(dev, &bpb, parent_cluster, &entry_ref);
        if (rc != FS_OK) {
            return rc;
        }
    } else {
        return rc;
    }

    while (written < size) {
        uint32_t cluster = fat12_dev_alloc_cluster(dev, &bpb);
        uint32_t lba;
        uint32_t sector_idx;

        if (cluster == 0u) {
            if (first_cluster != 0u) {
                (void)fat12_dev_free_cluster_chain(dev, &bpb, first_cluster);
            }
            if (have_entry != 0) {
                (void)fat12_dev_write_entry(dev, &entry_ref, leaf83, 0u, 0u, 0u);
            }
            return FS_ERR_NO_SPACE;
        }

        if (first_cluster == 0u) {
            first_cluster = cluster;
        }
        if (prev_cluster != 0u) {
            rc = fat12_dev_set_fat_entry(dev, &bpb, prev_cluster, (uint16_t)cluster);
            if (rc != FS_OK) {
                return rc;
            }
        }
        prev_cluster = cluster;
        lba = fat12_image_cluster_to_lba(&bpb, cluster);

        for (sector_idx = 0u; sector_idx < bpb.sectors_per_cluster && written < size; ++sector_idx) {
            uint32_t byte_idx;
            for (byte_idx = 0u; byte_idx < 512u; ++byte_idx) {
                if (written < size) {
                    g_fat12_work_sector[byte_idx] = (uint8_t)data[written++];
                } else {
                    g_fat12_work_sector[byte_idx] = 0u;
                }
            }
            rc = block_core_write(dev, lba + sector_idx, 1u, g_fat12_work_sector);
            if (rc != FS_OK) {
                return rc;
            }
        }
    }

    return fat12_dev_write_entry(dev, &entry_ref, leaf83, 0u, (uint16_t)first_cluster, size);
}

int fat12_core_unlink_on_device(block_device_t* dev, const char* path) {
    fat12_bpb_t bpb;
    char parent_path[FS_PATH_CAP];
    char leaf_name[FS_NAME_CAP];
    uint8_t leaf83[11];
    uint32_t parent_cluster = 0u;
    uint32_t first_cluster = 0u;
    uint8_t attr = 0u;
    fat12_entry_ref_t entry_ref;
    int rc;

    if (dev == 0 || path == 0) {
        return FS_ERR_INVALID;
    }

    rc = block_core_read(dev, 0u, 1u, g_fat12_work_sector);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_parse_bpb(g_fat12_work_sector, &bpb);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_split_create_path(path, parent_path, leaf_name);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_make_83_file_name(leaf_name, leaf83);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_dev_resolve_dir(dev, &bpb, parent_path, &parent_cluster);
    if (rc != FS_OK) {
        return rc;
    }
    rc = fat12_dev_find_entry(dev, &bpb, parent_cluster, leaf83, &first_cluster, &attr, &entry_ref);
    if (rc != FS_OK) {
        return rc;
    }
    if ((attr & FAT12_ATTR_DIRECTORY) != 0u) {
        return FS_ERR_IS_DIR;
    }
    if (fat12_exec_cluster_pinned(dev, first_cluster)) return FS_ERR_ACCESS;

    /*
     * Remove the directory entry first. If freeing the old chain then fails,
     * the worst case is leaked space rather than a live file pointing at
     * clusters that have already been returned to the free list.
     */
    rc = block_core_read(dev, entry_ref.lba, 1u, g_fat12_work_sector);
    if (rc != FS_OK) {
        return rc;
    }
    g_fat12_work_sector[entry_ref.offset] = FAT12_ENTRY_DELETED;
    rc = block_core_write(dev, entry_ref.lba, 1u, g_fat12_work_sector);
    if (rc != FS_OK) {
        return rc;
    }

    if (first_cluster != 0u) {
        rc = fat12_dev_free_cluster_chain(dev, &bpb, first_cluster);
        if (rc != FS_OK) {
            return rc;
        }
    }

    return FS_OK;
}

static uint8_t* fat12_image_find_entry_ptr(uint8_t* image, uint32_t image_size, const fat12_bpb_t* bpb,
                                           uint32_t dir_cluster, const uint8_t name83[11]) {
    uint32_t current_cluster = dir_cluster;

    if (dir_cluster == 0u) {
        uint32_t sector_index;
        uint32_t entry_index;

        for (sector_index = 0u; sector_index < bpb->root_dir_sectors; ++sector_index) {
            uint8_t* sector = fat12_image_sector(image, image_size, bpb->root_dir_lba + sector_index);
            if (sector == 0) {
                return 0;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t* entry = sector + entry_index * 32u;
                uint32_t i;
                uint8_t attr = entry[11];
                uint8_t same = 1u;

                if (entry[0] == FAT12_ENTRY_FREE) {
                    return 0;
                }

                if (entry[0] == FAT12_ENTRY_DELETED || (attr & FAT12_ATTR_VOLUME_ID) != 0u) {
                    continue;
                }

                for (i = 0u; i < 11u; ++i) {
                    if (entry[i] != name83[i]) {
                        same = 0u;
                        break;
                    }
                }

                if (same != 0u) {
                    return entry;
                }
            }
        }

        return 0;
    }

    while (current_cluster < 0xFF8u) {
        uint32_t sector_idx;
        uint32_t base_lba = fat12_image_cluster_to_lba(bpb, current_cluster);

        for (sector_idx = 0u; sector_idx < bpb->sectors_per_cluster; ++sector_idx) {
            uint8_t* sector = fat12_image_sector(image, image_size, base_lba + sector_idx);
            uint32_t entry_index;
            if (sector == 0) {
                return 0;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                uint8_t* entry = sector + entry_index * 32u;
                uint32_t i;
                uint8_t attr = entry[11];
                uint8_t same = 1u;

                if (entry[0] == FAT12_ENTRY_FREE) {
                    return 0;
                }

                if (entry[0] == FAT12_ENTRY_DELETED || (attr & FAT12_ATTR_VOLUME_ID) != 0u) {
                    continue;
                }

                for (i = 0u; i < 11u; ++i) {
                    if (entry[i] != name83[i]) {
                        same = 0u;
                        break;
                    }
                }

                if (same != 0u) {
                    return entry;
                }
            }
        }

        current_cluster = fat12_image_get_fat_entry(image, bpb, current_cluster);
    }

    return 0;
}

int fat12_core_create_dir_in_image(uint8_t* image, uint32_t image_size, const char* path) {
    fat12_bpb_t bpb;
    char parent_path[FS_PATH_CAP];
    char leaf_name[FS_NAME_CAP];
    uint8_t leaf83[11];
    uint8_t dot83[11] = {'.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
    uint8_t dotdot83[11] = {'.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
    uint32_t parent_cluster = 0u;
    uint32_t new_cluster;
    uint8_t* parent_entry;
    uint8_t* new_dir;
    uint8_t attr = 0u;
    int rc;

    if (image == 0 || image_size < 512u) {
        return FS_ERR_INVALID;
    }

    rc = fat12_parse_bpb(image, &bpb);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_split_create_path(path, parent_path, leaf_name);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_make_83_dir_name(leaf_name, leaf83);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_image_resolve_dir(image, image_size, &bpb, parent_path, &parent_cluster);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_image_find_in_dir(image, image_size, &bpb, parent_cluster, leaf83, 0, &attr);
    if (rc == FS_OK) {
        return ((attr & FAT12_ATTR_DIRECTORY) != 0u) ? FS_OK : FS_ERR_EXISTS;
    }
    if (rc != FS_ERR_NOT_FOUND) {
        return rc;
    }

    parent_entry = fat12_image_find_free_entry(image, image_size, &bpb, parent_cluster);
    if (parent_entry == 0) {
        return FS_ERR_NO_SPACE;
    }

    new_cluster = fat12_image_alloc_cluster(image, image_size, &bpb);
    if (new_cluster == 0u) {
        return FS_ERR_NO_SPACE;
    }

    fat12_image_write_dir_entry(parent_entry, leaf83, FAT12_ATTR_DIRECTORY, (uint16_t)new_cluster, 0u);

    new_dir = fat12_image_sector(image, image_size, fat12_image_cluster_to_lba(&bpb, new_cluster));
    if (new_dir == 0) {
        return FS_ERR_INVALID;
    }
    fat12_image_write_dir_entry(new_dir, dot83, FAT12_ATTR_DIRECTORY, (uint16_t)new_cluster, 0u);
    fat12_image_write_dir_entry(new_dir + 32u, dotdot83, FAT12_ATTR_DIRECTORY, (uint16_t)parent_cluster, 0u);

    return FS_OK;
}

int fat12_core_write_file_in_image(uint8_t* image, uint32_t image_size, const char* path, const char* data, uint32_t size) {
    fat12_bpb_t bpb;
    char parent_path[FS_PATH_CAP];
    char leaf_name[FS_NAME_CAP];
    uint8_t leaf83[11];
    uint32_t parent_cluster = 0u;
    uint32_t first_cluster = 0u;
    uint32_t prev_cluster = 0u;
    uint32_t written = 0u;
    uint8_t* entry;
    uint8_t attr = 0u;
    int rc;

    if (image == 0 || image_size < 512u || (data == 0 && size != 0u)) {
        return FS_ERR_INVALID;
    }

    rc = fat12_parse_bpb(image, &bpb);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_split_create_path(path, parent_path, leaf_name);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_make_83_file_name(leaf_name, leaf83);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_image_resolve_dir(image, image_size, &bpb, parent_path, &parent_cluster);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_image_find_in_dir(image, image_size, &bpb, parent_cluster, leaf83, &first_cluster, &attr);
    if (rc == FS_OK && (attr & FAT12_ATTR_DIRECTORY) != 0u) {
        return FS_ERR_EXISTS;
    }
    if (rc != FS_OK && rc != FS_ERR_NOT_FOUND) {
        return rc;
    }

    entry = fat12_image_find_entry_ptr(image, image_size, &bpb, parent_cluster, leaf83);
    if (entry != 0 && first_cluster != 0u) {
        fat12_image_free_cluster_chain(image, &bpb, first_cluster);
    }

    first_cluster = 0u;
    while (written < size) {
        uint32_t cluster = fat12_image_alloc_cluster(image, image_size, &bpb);
        uint32_t lba;
        uint32_t sector_idx;

        if (cluster == 0u) {
            if (first_cluster != 0u) {
                fat12_image_free_cluster_chain(image, &bpb, first_cluster);
            }
            return FS_ERR_NO_SPACE;
        }

        if (first_cluster == 0u) {
            first_cluster = cluster;
        }
        if (prev_cluster != 0u) {
            fat12_image_set_fat_entry(image, &bpb, prev_cluster, (uint16_t)cluster);
        }
        prev_cluster = cluster;

        lba = fat12_image_cluster_to_lba(&bpb, cluster);
        for (sector_idx = 0u; sector_idx < bpb.sectors_per_cluster && written < size; ++sector_idx) {
            uint8_t* sector = fat12_image_sector(image, image_size, lba + sector_idx);
            uint32_t byte_idx;
            if (sector == 0) {
                return FS_ERR_INVALID;
            }
            for (byte_idx = 0u; byte_idx < 512u && written < size; ++byte_idx) {
                sector[byte_idx] = (uint8_t)data[written++];
            }
        }
    }

    if (entry == 0) {
        entry = fat12_image_find_free_entry(image, image_size, &bpb, parent_cluster);
        if (entry == 0) {
            if (first_cluster != 0u) {
                fat12_image_free_cluster_chain(image, &bpb, first_cluster);
            }
            return FS_ERR_NO_SPACE;
        }
    }

    fat12_image_write_dir_entry(entry, leaf83, 0u, (uint16_t)first_cluster, size);
    return FS_OK;
}

/* Read the on-disk geometry; classify FAT by data cluster count, not the
 * optional type label. The writable boot driver remains FAT12-only. */
static int fat_mount_volume(block_device_t* dev, int allow_large_fat) {
    fat12_bpb_t bpb;
    uint32_t total, data, clusters, fat_size, root_cluster = 0u;
    uint32_t first_fat, reserved_cluster, needed_bytes;
    uint32_t fsinfo = 0u, backup_info = 0u;
    int mirrored = 1;
    uint16_t fat16;
    uint8_t bits;
    int rc = block_core_read(dev, 0u, 1u, g_fat12_sector);
    if (rc != FS_OK) return rc;
    const uint8_t* sector = g_fat12_sector;
    bpb.bytes_per_sector = fat12_le16(sector + 11u);
    bpb.sectors_per_cluster = sector[13u];
    bpb.reserved_sectors = fat12_le16(sector + 14u);
    bpb.fat_count = sector[16u];
    bpb.root_entry_count = fat12_le16(sector + 17u);
    fat16 = fat12_le16(sector + 22u);
    fat_size = fat16 ? fat16 : fat12_le32(sector + 36u);
    bpb.sectors_per_fat = fat_size;
    total = fat12_image_total_sectors(sector);
    unsigned spc = bpb.sectors_per_cluster;
    if (sector[510] != 0x55u || sector[511] != 0xaau || bpb.bytes_per_sector != 512u ||
        !spc || (spc & (spc - 1u)) || !bpb.reserved_sectors || !bpb.fat_count ||
        !fat_size || total > dev->sector_count || total <= bpb.reserved_sectors ||
        fat_size > (total - bpb.reserved_sectors) / bpb.fat_count)
        return FS_ERR_INVALID;
    bpb.root_dir_lba = bpb.reserved_sectors + (uint32_t)bpb.fat_count * fat_size;
    bpb.root_dir_sectors = ((uint32_t)bpb.root_entry_count * 32u + 511u) / 512u;
    if (bpb.root_dir_sectors >= total - bpb.root_dir_lba) return FS_ERR_INVALID;
    data = bpb.root_dir_lba + bpb.root_dir_sectors;
    clusters = (total - data) / spc;
    if (!clusters || clusters > 0x0fffffeeu) return FS_ERR_INVALID;
    bits = clusters < 4085u ? 12u : clusters < 65525u ? 16u : 32u;
    if (!allow_large_fat && bits != 12u) return FS_ERR_INVALID;
    first_fat = bpb.reserved_sectors;
    if (bits == 32u) {
        uint16_t flags = fat12_le16(sector + 40u);
        if (fat16 || bpb.root_entry_count || fat12_le16(sector + 19u) ||
            fat12_le16(sector + 42u)) return FS_ERR_INVALID;
        root_cluster = fat12_le32(sector + 44u);
        reserved_cluster = 0x0ffffff0u;
        needed_bytes = (clusters + 2u) * 4u;
        if (root_cluster < 2u || root_cluster >= reserved_cluster ||
            root_cluster - 2u >= clusters) return FS_ERR_INVALID;
        uint32_t info = fat12_le16(sector + 48u), backup = fat12_le16(sector + 50u);
        if (info && info < bpb.reserved_sectors) {
            fsinfo = info;
            if (backup && backup < bpb.reserved_sectors && info < bpb.reserved_sectors - backup)
                backup_info = backup + info;
        }
        if (flags & 0x80u) {
            mirrored = 0;
            unsigned active = flags & 0x0fu;
            if (active >= bpb.fat_count) return FS_ERR_INVALID;
            first_fat += active * fat_size;
        }
    } else {
        if (!fat16 || !bpb.root_entry_count) return FS_ERR_INVALID;
        reserved_cluster = bits == 12u ? 0xff0u : 0xfff0u;
        needed_bytes = bits == 12u ? ((clusters + 2u) * 3u + 1u) / 2u :
                                     (clusters + 2u) * 2u;
    }
    if ((needed_bytes + 511u) / 512u > fat_size) return FS_ERR_INVALID;

    for (unsigned i = 0u; i < FAT12_OPEN_FILE_CAP; ++i) {
        volume->open_files[i].used = 0u;
        volume->open_files[i].exec_pinned = 0u;
    }
    volume->bpb = bpb;
    volume->cluster_count = clusters;
    volume->root_cluster = root_cluster;
    volume->first_fat_lba = first_fat;
    volume->reserved_cluster = reserved_cluster;
    volume->fat_bits = bits;
    volume->fat_mirrored = (uint8_t)mirrored;
    volume->secondary_rw = 0u;
    volume->write_failed = 0u;
    volume->fsinfo_dirty = 0u;
    volume->fsinfo_sector = fsinfo;
    volume->backup_fsinfo = backup_info;
    volume->free_clusters = 0xffffffffu;
    volume->next_free = 2u;
    volume->dev = dev;
    volume->cwd[0] = '/';
    volume->cwd[1] = '\0';
    volume->cwd_cluster = root_cluster;
    return FS_OK;
}

int fat12_core_mount(block_device_t* dev) {
    return fat_mount_volume(dev, 0);
}

void fat12_core_select_volume(fat12_volume_t* selected) {
    volume = selected ? selected : &root_volume;
}

int fat12_core_create_volume(block_device_t* dev, fat12_volume_t** out) {
    fat12_volume_t* selected = kmalloc_core(sizeof(*selected));
    int rc;
    if (!selected) return FS_ERR_NO_SPACE;
    fat12_core_select_volume(selected);
    rc = fat_mount_volume(dev, 1);
    fat12_core_select_volume(0);
    if (rc != FS_OK) { kfree_core(selected); return rc; }
    *out = selected;
    return FS_OK;
}

unsigned fat12_core_volume_type(const fat12_volume_t* selected) {
    return selected->fat_bits;
}

void fat12_core_destroy_volume(fat12_volume_t* selected) {
    if (selected) kfree_core(selected);
}

static int fat12_valid_cluster(uint32_t cluster) {
    return cluster >= 2u && cluster < volume->reserved_cluster && cluster - 2u < volume->cluster_count;
}

static int fat12_init(void) {
    return (volume->dev == 0) ? FS_ERR_INVALID : FS_OK;
}

uint32_t fat12_core_buffer_bytes(void) {
    return (uint32_t)(sizeof(g_fat12_sector) +
                      sizeof(g_fat12_work_sector) +
                      sizeof(g_fat12_write_buffer));
}

static const char* fat12_get_cwd_path(void) {
    return volume->cwd;
}

static uint32_t fat12_cluster_to_lba(uint32_t cluster) {
    if (cluster < 2u) {
        return volume->bpb.root_dir_lba;
    }
    return volume->bpb.root_dir_lba + volume->bpb.root_dir_sectors + (cluster - 2u) * (uint32_t)volume->bpb.sectors_per_cluster;
}

static int fat_read_entry(uint32_t cluster, uint32_t* value) {
    uint32_t offset, next;
    uint8_t sec_buf[512];
    if (!fat12_valid_cluster(cluster)) return FS_ERR_INVALID;
    if (volume == &root_volume && root_cluster_index) {
        if (root_index_dirty) fat12_rebuild_ram_index();
        *value = root_cluster_index[cluster];
        return FS_OK;
    }
    if (volume->fat_bits == 12u) offset = cluster + cluster / 2u;
    else if (volume->fat_bits == 16u) offset = cluster * 2u;
    else offset = cluster * 4u;
    uint32_t sector = volume->first_fat_lba + offset / 512u;
    uint32_t pos = offset % 512u;
    int rc = block_core_read(volume->dev, sector, 1u, sec_buf);
    if (rc != FS_OK) return rc;
    if (volume->fat_bits == 12u) {
        if (pos == 511u) {
            next = sec_buf[pos];
            rc = block_core_read(volume->dev, sector + 1u, 1u, sec_buf);
            if (rc != FS_OK) return rc;
            next |= (uint32_t)sec_buf[0] << 8;
        } else next = fat12_le16(sec_buf + pos);
        next = (cluster & 1u) ? next >> 4 : next & 0xfffu;
    } else if (volume->fat_bits == 16u) next = fat12_le16(sec_buf + pos);
    else next = fat12_le32(sec_buf + pos) & 0x0fffffffu;
    *value = next;
    return FS_OK;
}

static uint32_t fat12_get_next_cluster(uint32_t cluster) {
    uint32_t next;
    if (fat_read_entry(cluster, &next) != FS_OK) return 0u;
    return next >= volume->reserved_cluster + 8u ? FAT_CHAIN_END : next;
}

static uint32_t fat_entry_cluster(const uint8_t* entry) {
    uint32_t cluster = fat12_le16(entry + 26u);
    if (volume->fat_bits == 32u)
        cluster |= ((uint32_t)fat12_le16(entry + 20u) & 0xfffu) << 16;
    return cluster;
}

/* Brent's cycle detection avoids a second FAT lookup per cluster. */

static uint32_t fat_chain_advance(fat_chain_walk_t* walk, uint32_t cluster) {
    uint32_t next = fat12_get_next_cluster(cluster);
    if (next == walk->checkpoint) return 0u;
    if (++walk->steps == walk->span) {
        walk->checkpoint = next;
        walk->span *= 2u;
        walk->steps = 0u;
    }
    return next;
}

static int fat_file_size_valid(uint32_t size) {
    uint32_t cluster_bytes = (uint32_t)volume->bpb.sectors_per_cluster * 512u;
    return !size || (size - 1u) / cluster_bytes < volume->cluster_count;
}

static int fat12_scan_entry_in_dir(uint32_t dir_cluster, const char* name, uint32_t* out_cluster, uint8_t* out_attr, uint32_t* out_size) {
    uint32_t current_cluster = dir_cluster;
    char entry_name[FS_NAME_CAP];
    char lfn_name[FS_NAME_CAP];
    uint8_t lfn_valid = 0u;
    int rc;

    lfn_name[0] = '\0';

    if (dir_cluster == 0u) {
        uint32_t sector_index;
        uint32_t entry_index;

        for (sector_index = 0u; sector_index < volume->bpb.root_dir_sectors; ++sector_index) {
            rc = block_core_read(volume->dev, volume->bpb.root_dir_lba + sector_index, 1u, g_fat12_sector);
            if (rc != FS_OK) {
                return rc;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                const uint8_t* entry = g_fat12_sector + (entry_index * 32u);
                uint8_t first = entry[0];
                uint8_t attr = entry[11];

                if (first == FAT12_ENTRY_FREE) {
                    return FS_ERR_NOT_FOUND;
                }

                if (first == FAT12_ENTRY_DELETED) {
                    fat12_lfn_clear(lfn_name, &lfn_valid);
                    continue;
                }

                if (attr == FAT12_ATTR_LONG_NAME) {
                    fat12_lfn_read_entry(lfn_name, &lfn_valid, entry);
                    continue;
                }

                if ((attr & FAT12_ATTR_VOLUME_ID) != 0u) {
                    fat12_lfn_clear(lfn_name, &lfn_valid);
                    continue;
                }

                fat12_copy_display_name(entry_name, entry, lfn_name, lfn_valid);
                fat12_lfn_clear(lfn_name, &lfn_valid);
                if (fat12_name_eq(entry_name, name) != 0) {
                    uint32_t start_clust = fat_entry_cluster(entry);
                    if (out_cluster) *out_cluster = start_clust;
                    if (out_attr) *out_attr = attr;
                    if (out_size) *out_size = fat12_le32(entry + 28u);
                    return FS_OK;
                }
            }
        }
        return FS_ERR_NOT_FOUND;
    } else {
        uint32_t visited = 0u;
        fat_chain_walk_t walk = {current_cluster, 1u, 0u};
        while (current_cluster != FAT_CHAIN_END) {
            if (!fat12_valid_cluster(current_cluster) || ++visited > volume->cluster_count)
                return FS_ERR_INVALID;
            uint32_t sector_idx;
            uint32_t base_lba = fat12_cluster_to_lba(current_cluster);

            for (sector_idx = 0u; sector_idx < volume->bpb.sectors_per_cluster; ++sector_idx) {
                rc = block_core_read(volume->dev, base_lba + sector_idx, 1u, g_fat12_sector);
                if (rc != FS_OK) {
                    return rc;
                }

                uint32_t entry_index;
                for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                    const uint8_t* entry = g_fat12_sector + (entry_index * 32u);
                    uint8_t first = entry[0];
                    uint8_t attr = entry[11];

                    if (first == FAT12_ENTRY_FREE) {
                        return FS_ERR_NOT_FOUND;
                    }

                    if (first == FAT12_ENTRY_DELETED) {
                        fat12_lfn_clear(lfn_name, &lfn_valid);
                        continue;
                    }

                    if (attr == FAT12_ATTR_LONG_NAME) {
                        fat12_lfn_read_entry(lfn_name, &lfn_valid, entry);
                        continue;
                    }

                    if ((attr & FAT12_ATTR_VOLUME_ID) != 0u) {
                        fat12_lfn_clear(lfn_name, &lfn_valid);
                        continue;
                    }

                    fat12_copy_display_name(entry_name, entry, lfn_name, lfn_valid);
                    fat12_lfn_clear(lfn_name, &lfn_valid);
                    if (fat12_name_eq(entry_name, name) != 0) {
                        uint32_t start_clust = fat_entry_cluster(entry);
                        if (out_cluster) *out_cluster = start_clust;
                        if (out_attr) *out_attr = attr;
                        if (out_size) *out_size = fat12_le32(entry + 28u);
                        return FS_OK;
                    }
                }
            }
            current_cluster = fat_chain_advance(&walk, current_cluster);
        }
        return FS_ERR_NOT_FOUND;
    }
}

static int fat12_find_entry_in_dir(uint32_t dir_cluster, const char* name,
                                  uint32_t* out_cluster, uint8_t* out_attr, uint32_t* out_size) {
    uint32_t cluster, size;
    uint8_t attr;
    int rc;
    if (volume != &root_volume || !root_dir_cache)
        return fat12_scan_entry_in_dir(dir_cluster, name, out_cluster, out_attr, out_size);
    for (uint32_t i = 0u; i < FAT12_DIR_CACHE_CAP; ++i) {
        fat12_dir_cache_t* entry = &root_dir_cache[i];
        if (entry->valid && entry->dir == dir_cluster && fat12_name_eq(entry->name, name)) {
            if (out_cluster) *out_cluster = entry->cluster;
            if (out_attr) *out_attr = entry->attr;
            if (out_size) *out_size = entry->size;
            return FS_OK;
        }
    }
    rc = fat12_scan_entry_in_dir(dir_cluster, name, &cluster, &attr, &size);
    if (rc != FS_OK) return rc;
    fat12_dir_cache_t* entry = &root_dir_cache[root_dir_cursor++ % FAT12_DIR_CACHE_CAP];
    entry->dir = dir_cluster;
    entry->cluster = cluster;
    entry->attr = attr;
    entry->size = size;
    fat12_copy_string(entry->name, sizeof(entry->name), name);
    entry->valid = 1u;
    if (out_cluster) *out_cluster = cluster;
    if (out_attr) *out_attr = attr;
    if (out_size) *out_size = size;
    return FS_OK;
}

static int fat12_resolve_path_info(const char* path, uint32_t* out_cluster, uint8_t* out_is_dir, uint32_t* out_size) {
    uint8_t current_is_dir = 1u;
    uint32_t current_size = 0u;

    if (path == 0 || path[0] == '\0') {
        return FS_ERR_INVALID;
    }

    uint32_t current_cluster = volume->cwd_cluster;
    const char* cursor = path;

    if (path[0] == '/') {
        current_cluster = volume->root_cluster;
        while (*cursor == '/') {
            ++cursor;
        }
    }

    char component[FS_NAME_CAP];
    while (*cursor != '\0') {
        uint32_t len = 0u;
        while (*cursor != '\0' && *cursor != '/') {
            if (len + 1u >= FS_NAME_CAP) {
                return FS_ERR_INVALID;
            }
            component[len++] = *cursor++;
        }
        component[len] = '\0';

        while (*cursor == '/') {
            ++cursor;
        }

        if (len == 0u || fat12_streq(component, ".") != 0) {
            continue;
        }

        if (fat12_streq(component, "..") != 0 && current_cluster == volume->root_cluster) {
            continue;
        }

        uint32_t next_cluster = 0u;
        uint32_t next_size = 0u;
        uint8_t attr = 0u;
        int rc = fat12_find_entry_in_dir(current_cluster, component, &next_cluster, &attr, &next_size);
        if (rc != FS_OK) {
            return rc;
        }

        if (*cursor != '\0') {
            if ((attr & FAT12_ATTR_DIRECTORY) == 0u) {
                return FS_ERR_NOT_DIR;
            }
        }

        if ((attr & FAT12_ATTR_DIRECTORY) != 0u) {
            if (!next_cluster && fat12_streq(component, "..")) next_cluster = volume->root_cluster;
            if (next_cluster != volume->root_cluster && !fat12_valid_cluster(next_cluster))
                return FS_ERR_INVALID;
        }
        current_cluster = next_cluster;
        current_size = next_size;
        current_is_dir = ((attr & FAT12_ATTR_DIRECTORY) != 0u) ? 1u : 0u;
        if (out_is_dir) {
            *out_is_dir = current_is_dir;
        }
    }

    if (out_cluster) {
        *out_cluster = current_cluster;
    }
    if (out_is_dir) {
        *out_is_dir = current_is_dir;
    }
    if (out_size) {
        *out_size = current_size;
    }

    return FS_OK;
}

static int fat12_resolve_path(const char* path, uint32_t* out_cluster, uint8_t* out_is_dir) {
    return fat12_resolve_path_info(path, out_cluster, out_is_dir, 0);
}

static void fat12_normalize_path(char* dst, const char* path) {
    char temp[FS_PATH_CAP];

    if (path[0] == '/') {
        temp[0] = '\0';
    } else {
        fat12_copy_string(temp, FS_PATH_CAP, volume->cwd);
    }

    const char* cursor = path;
    if (path[0] == '/') {
        while (*cursor == '/') ++cursor;
    }

    while (*cursor != '\0') {
        char comp[FS_NAME_CAP];
        uint32_t comp_len = 0u;
        while (*cursor != '\0' && *cursor != '/') {
            if (comp_len + 1u < FS_NAME_CAP) {
                comp[comp_len++] = *cursor;
            }
            ++cursor;
        }
        comp[comp_len] = '\0';
        while (*cursor == '/') ++cursor;

        if (comp_len == 0u || fat12_streq(comp, ".") != 0) {
            continue;
        }

        if (fat12_streq(comp, "..") != 0) {
            uint32_t len = 0u;
            while (temp[len] != '\0') ++len;
            while (len > 0u && temp[len - 1u] != '/') {
                --len;
            }
            if (len > 1u && temp[len - 1u] == '/') {
                temp[len - 1u] = '\0';
            } else if (len == 1u) {
                temp[1] = '\0';
            } else {
                temp[0] = '\0';
            }
        } else {
            uint32_t len = 0u;
            while (temp[len] != '\0') ++len;
            if (len == 0u || temp[len - 1u] != '/') {
                if (len + 1u < FS_PATH_CAP) {
                    temp[len++] = '/';
                    temp[len] = '\0';
                }
            }
            uint32_t i = 0u;
            while (comp[i] != '\0' && len + 1u < FS_PATH_CAP) {
                temp[len++] = comp[i++];
            }
            temp[len] = '\0';
        }
    }

    if (temp[0] == '\0') {
        dst[0] = '/';
        dst[1] = '\0';
    } else {
        fat12_copy_string(dst, FS_PATH_CAP, temp);
    }
}

static int fat12_change_dir(const char* path) {
    if (path == 0 || path[0] == '\0') {
        return FS_ERR_INVALID;
    }

    uint32_t target_cluster = 0u;
    uint8_t is_dir = 0u;
    int rc = fat12_resolve_path(path, &target_cluster, &is_dir);
    if (rc != FS_OK) {
        return rc;
    }

    if (is_dir == 0u) {
        return FS_ERR_NOT_DIR;
    }

    volume->cwd_cluster = target_cluster;
    
    char new_path[FS_PATH_CAP];
    fat12_normalize_path(new_path, path);
    fat12_copy_string(volume->cwd, FS_PATH_CAP, new_path);

    return FS_OK;
}

#include "fat_write.inc"

static int fat12_make_dir(const char* path) {
    if (volume->secondary_rw) return fat_rw_mkdir(path);
    if (volume->fat_bits != 12u || volume->dev == 0 || volume->dev->write == 0) {
        return FS_ERR_READ_ONLY;
    }

    return fat12_core_create_dir_on_device(volume->dev, path);
}

static int fat12_read_file(const char* path, char* buffer, uint32_t cap, uint32_t* out_size) {
    uint32_t cluster = 0u;
    uint32_t size = 0u;
    uint32_t copied = 0u;
    uint8_t is_dir = 0u;
    int rc;

    if (buffer == 0 || out_size == 0) {
        return FS_ERR_INVALID;
    }

    rc = fat12_resolve_path_info(path, &cluster, &is_dir, &size);
    if (rc != FS_OK) {
        return rc;
    }

    if (is_dir != 0u) {
        return FS_ERR_NOT_DIR;
    }

    if (!fat_file_size_valid(size))
        return FS_ERR_INVALID;
    *out_size = size;
    if (cap < size) {
        return FS_ERR_NO_SPACE;
    }

    fat_chain_walk_t walk = {cluster, 1u, 0u};
    while (copied < size) {
        uint32_t sector_idx;
        uint32_t base_lba;

        if (!fat12_valid_cluster(cluster)) {
            return FS_ERR_INVALID;
        }

        base_lba = fat12_cluster_to_lba(cluster);
        for (sector_idx = 0u; sector_idx < volume->bpb.sectors_per_cluster && copied < size; ++sector_idx) {
            uint32_t chunk = size - copied;
            uint32_t i;

            if (chunk > 512u) {
                chunk = 512u;
            }

            rc = block_core_read(volume->dev, base_lba + sector_idx, 1u, g_fat12_sector);
            if (rc != FS_OK) {
                return rc;
            }

            for (i = 0u; i < chunk; ++i) {
                buffer[copied + i] = (char)g_fat12_sector[i];
            }
            copied += chunk;
        }

        if (copied < size) {
            cluster = fat_chain_advance(&walk, cluster);
        }
    }

    return FS_OK;
}

static int fat12_open(const char* path, uint32_t flags, uint32_t* out_node_id) {
    uint32_t cluster = 0u;
    uint32_t size = 0u;
    uint8_t is_dir = 0u;
    uint32_t mode;
    uint32_t i;
    int rc;

    if (path == 0 || out_node_id == 0) {
        return FS_ERR_INVALID;
    }

    if (volume->secondary_rw) return fat_rw_open(path, flags, out_node_id);
    mode = flags & FS_O_RDWR;
    if (volume->fat_bits != 12u && (flags & (FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC | FS_O_APPEND)))
        return FS_ERR_READ_ONLY;
    rc = fat12_resolve_path_info(path, &cluster, &is_dir, &size);

    if (rc == FS_ERR_NOT_FOUND && (flags & FS_O_CREAT) != 0u) {
        if (volume->fat_bits != 12u || volume->dev == 0 || volume->dev->write == 0) {
            return FS_ERR_READ_ONLY;
        }
        if (mode != FS_O_WRONLY && mode != FS_O_RDWR) {
            return FS_ERR_INVALID;
        }

        rc = fat12_core_write_file_on_device(volume->dev, path, 0, 0u);
        if (rc != FS_OK) {
            return rc;
        }
        rc = fat12_resolve_path_info(path, &cluster, &is_dir, &size);
    }

    if (rc != FS_OK) {
        return rc;
    }
    if (is_dir != 0u) {
        return FS_ERR_IS_DIR;
    }
    if (!fat_file_size_valid(size))
        return FS_ERR_INVALID;

    if ((flags & FS_O_TRUNC) != 0u) {
        if (mode != FS_O_WRONLY && mode != FS_O_RDWR) {
            return FS_ERR_INVALID;
        }
        if (volume->fat_bits != 12u || volume->dev == 0 || volume->dev->write == 0) {
            return FS_ERR_READ_ONLY;
        }

        rc = fat12_core_write_file_on_device(volume->dev, path, 0, 0u);
        if (rc != FS_OK) {
            return rc;
        }
        cluster = 0u;
        size = 0u;
    }

    for (i = 0u; i < FAT12_OPEN_FILE_CAP; ++i) {
        if (volume->open_files[i].used == 0u) {
            volume->open_files[i].used = 1u;
            volume->open_files[i].exec_pinned = 0u;
            volume->open_files[i].cluster = cluster;
            volume->open_files[i].size = size;
            volume->open_files[i].flags = flags;
            volume->open_files[i].read_cluster = cluster;
            volume->open_files[i].read_index = 0u;
            volume->open_files[i].read_walk = (fat_chain_walk_t){cluster, 1u, 0u};
            fat12_copy_string(volume->open_files[i].path, FS_PATH_CAP, path);
            *out_node_id = i + 1u;
            return FS_OK;
        }
    }

    return FS_ERR_NO_SPACE;
}

int fat12_core_pin_exec(uint32_t node_id) {
    fat12_open_file_t* file;

    if (!node_id || node_id > FAT12_OPEN_FILE_CAP) return FS_ERR_INVALID;
    file = &volume->open_files[node_id - 1u];
    if (!file->used || !file->cluster || (file->flags & FS_O_RDWR) != FS_O_RDONLY) {
        return FS_ERR_INVALID;
    }
    file->exec_pinned = 1u;
    return FS_OK;
}

void fat12_core_unpin_exec(uint32_t node_id) {
    if (node_id && node_id <= FAT12_OPEN_FILE_CAP) {
        volume->open_files[node_id - 1u].exec_pinned = 0u;
    }
}

static int fat12_read(uint32_t node_id, uint32_t offset, char* buffer, uint32_t cap, uint32_t* out_size) {
    fat12_open_file_t* file;
    uint32_t cluster;
    uint32_t cluster_bytes;
    uint32_t copied = 0u;
    uint32_t target;
    int rc;

    if (node_id == 0u || node_id > FAT12_OPEN_FILE_CAP || buffer == 0 || out_size == 0) {
        return FS_ERR_INVALID;
    }

    file = &volume->open_files[node_id - 1u];
    if (file->used == 0u) {
        return FS_ERR_INVALID;
    }

    if (offset >= file->size) {
        *out_size = 0u;
        return FS_OK;
    }

    target = file->size - offset;
    if (target > cap) {
        target = cap;
    }

    if (target == 0u) {
        *out_size = 0u;
        return FS_OK;
    }

    cluster = file->cluster;
    fat_chain_walk_t walk = {cluster, 1u, 0u};
    cluster_bytes = (uint32_t)volume->bpb.sectors_per_cluster * 512u;
    uint32_t wanted = offset / cluster_bytes;
    uint32_t index = 0u;
    offset %= cluster_bytes;
    /* The larger FAT formats are read-only, so a sequential position can
     * be reused safely across reads without walking from the start. */
    if (volume->fat_bits != 12u && file->read_index <= wanted) {
        cluster = file->read_cluster;
        index = file->read_index;
        walk = file->read_walk;
    }
    while (index < wanted) {
        if (!fat12_valid_cluster(cluster)) return FS_ERR_INVALID;
        cluster = fat_chain_advance(&walk, cluster);
        ++index;
    }

    while (copied < target) {
        uint32_t base_lba;
        uint32_t sector_idx;

        if (!fat12_valid_cluster(cluster)) {
            return FS_ERR_INVALID;
        }

        base_lba = fat12_cluster_to_lba(cluster);
        for (sector_idx = 0u; sector_idx < volume->bpb.sectors_per_cluster && copied < target; ++sector_idx) {
            uint32_t sector_offset = 0u;
            uint32_t chunk;
            uint32_t i;

            if (offset >= 512u) {
                offset -= 512u;
                continue;
            }

            sector_offset = offset;
            offset = 0u;
            rc = block_core_read(volume->dev, base_lba + sector_idx, 1u, g_fat12_sector);
            if (rc != FS_OK) {
                return rc;
            }

            chunk = 512u - sector_offset;
            if (chunk > target - copied) {
                chunk = target - copied;
            }

            for (i = 0u; i < chunk; ++i) {
                buffer[copied + i] = (char)g_fat12_sector[sector_offset + i];
            }
            copied += chunk;
        }

        if (copied < target) {
            cluster = fat_chain_advance(&walk, cluster);
            ++index;
        }
    }

    if (volume->fat_bits != 12u) {
        file->read_cluster = cluster;
        file->read_index = index;
        file->read_walk = walk;
    }
    *out_size = copied;
    return FS_OK;
}

static int fat12_write(uint32_t node_id, uint32_t offset, const char* buffer, uint32_t size, uint32_t* out_written) {
    fat12_open_file_t* file;
    uint32_t mode;
    uint32_t new_size;
    uint32_t i;
    uint32_t cluster = 0u;
    uint32_t actual_size = 0u;
    uint8_t is_dir = 0u;
    int rc;

    if (node_id == 0u || node_id > FAT12_OPEN_FILE_CAP || out_written == 0 ||
        (size != 0u && buffer == 0)) {
        return FS_ERR_INVALID;
    }

    file = &volume->open_files[node_id - 1u];
    if (file->used == 0u) {
        return FS_ERR_INVALID;
    }

    if (volume->secondary_rw) return fat_rw_write(file, offset, buffer, size, out_written);
    mode = file->flags & FS_O_RDWR;
    if (mode != FS_O_WRONLY && mode != FS_O_RDWR) {
        return FS_ERR_READ_ONLY;
    }
    if (volume->fat_bits != 12u || volume->dev == 0 || volume->dev->write == 0) {
        return FS_ERR_READ_ONLY;
    }

    if (size == 0u) {
        *out_written = 0u;
        return FS_OK;
    }

    if (offset > FAT12_WRITE_BUFFER_CAP || size > FAT12_WRITE_BUFFER_CAP - offset) {
        return FS_ERR_NO_SPACE;
    }

    if (file->size > FAT12_WRITE_BUFFER_CAP) {
        return FS_ERR_NO_SPACE;
    }

    if (file->size != 0u) {
        rc = fat12_read_file(file->path, (char*)g_fat12_write_buffer,
                             FAT12_WRITE_BUFFER_CAP, &actual_size);
        if (rc != FS_OK) {
            return rc;
        }
        file->size = actual_size;
    }

    for (i = file->size; i < offset; ++i) {
        g_fat12_write_buffer[i] = 0u;
    }
    for (i = 0u; i < size; ++i) {
        g_fat12_write_buffer[offset + i] = (uint8_t)buffer[i];
    }

    new_size = file->size;
    if (offset + size > new_size) {
        new_size = offset + size;
    }

    /*
     * Commit every write syscall to the physical FAT12 device immediately.
     * There is no dirty queue and no shutdown-time flush.
     */
    rc = fat12_core_write_file_on_device(volume->dev, file->path,
                                         (const char*)g_fat12_write_buffer,
                                         new_size);
    if (rc != FS_OK) {
        return rc;
    }

    rc = fat12_resolve_path_info(file->path, &cluster, &is_dir, &actual_size);
    if (rc != FS_OK || is_dir != 0u) {
        return (rc != FS_OK) ? rc : FS_ERR_INVALID;
    }

    file->cluster = cluster;
    file->size = actual_size;
    *out_written = size;
    return FS_OK;
}

static int fat12_size(uint32_t node_id, uint32_t* out_size) {
    fat12_open_file_t* file;

    if (node_id == 0u || node_id > FAT12_OPEN_FILE_CAP || out_size == 0) {
        return FS_ERR_INVALID;
    }

    file = &volume->open_files[node_id - 1u];
    if (file->used == 0u) {
        return FS_ERR_INVALID;
    }

    *out_size = file->size;
    return FS_OK;
}

static int fat12_close(uint32_t node_id) {
    if (node_id == 0u || node_id > FAT12_OPEN_FILE_CAP) {
        return FS_ERR_INVALID;
    }

    volume->open_files[node_id - 1u].used = 0u;
    volume->open_files[node_id - 1u].path[0] = '\0';
    volume->open_files[node_id - 1u].flags = 0u;
    volume->open_files[node_id - 1u].cluster = 0u;
    volume->open_files[node_id - 1u].size = 0u;
    return FS_OK;
}

static int fat12_stat(const char* path, fs_stat_t* out_stat) {
    uint32_t cluster = 0u;
    uint32_t size = 0u;
    uint8_t is_dir = 0u;
    int rc;

    if (path == 0 || out_stat == 0) {
        return FS_ERR_INVALID;
    }

    rc = fat12_resolve_path_info(path, &cluster, &is_dir, &size);
    if (rc != FS_OK) {
        return rc;
    }

    (void)cluster;
    out_stat->mode = (is_dir != 0u) ? FS_MODE_DIR : FS_MODE_FILE;
    out_stat->size = (is_dir != 0u) ? 0u : size;
    return FS_OK;
}

static int fat12_fstat(uint32_t node_id, fs_stat_t* out_stat) {
    fat12_open_file_t* file;

    if (node_id == 0u || node_id > FAT12_OPEN_FILE_CAP || out_stat == 0) {
        return FS_ERR_INVALID;
    }

    file = &volume->open_files[node_id - 1u];
    if (file->used == 0u) {
        return FS_ERR_INVALID;
    }

    out_stat->mode = FS_MODE_FILE;
    out_stat->size = file->size;
    return FS_OK;
}

/* Remove only empty FAT12 directories: caller walks children first. */
static int fat12_rmdir(const char* path) {
    fat12_bpb_t bpb;
    char parent_path[FS_PATH_CAP], leaf_name[FS_NAME_CAP];
    uint8_t name83[11], attr = 0u;
    uint32_t parent_cluster = 0u, first_cluster = 0u;
    uint32_t current, visited = 0u;
    fat12_entry_ref_t ref;
    int rc;
    if (volume->secondary_rw) return fat_rw_remove(path, 1);
    if (volume->fat_bits != 12u || !volume->dev || !volume->dev->write || !path) return FS_ERR_READ_ONLY;
    if (fat12_streq(path, "/") || fat12_streq(path, volume->cwd))
        return FS_ERR_INVALID;
    rc = block_core_read(volume->dev, 0u, 1u, g_fat12_work_sector);
    if (rc != FS_OK) return rc;
    rc = fat12_parse_bpb(g_fat12_work_sector, &bpb);
    if (rc != FS_OK) return rc;
    rc = fat12_split_create_path(path, parent_path, leaf_name);
    if (rc != FS_OK) return rc;
    rc = fat12_make_83_dir_name(leaf_name, name83);
    if (rc != FS_OK) return rc;
    rc = fat12_dev_resolve_dir(volume->dev, &bpb, parent_path, &parent_cluster);
    if (rc != FS_OK) return rc;
    rc = fat12_dev_find_entry(volume->dev, &bpb, parent_cluster, name83,
                              &first_cluster, &attr, &ref);
    if (rc != FS_OK) return rc;
    if (!(attr & FAT12_ATTR_DIRECTORY) || first_cluster < 2u)
        return FS_ERR_NOT_DIR;
    current = first_cluster;
    while (current >= 2u && current < 0xFF8u && visited++ < 4096u) {
        uint32_t sector;
        uint16_t next;
        for (sector = 0u; sector < bpb.sectors_per_cluster; ++sector) {
            uint32_t j;
            rc = block_core_read(volume->dev,
                fat12_image_cluster_to_lba(&bpb, current) + sector,
                1u, g_fat12_work_sector);
            if (rc != FS_OK) return rc;
            for (j = 0u; j < 16u; ++j) {
                const uint8_t* e = g_fat12_work_sector + j * 32u;
                if (e[0] == FAT12_ENTRY_FREE) break;
                if (e[0] == FAT12_ENTRY_DELETED ||
                    e[11] == FAT12_ATTR_LONG_NAME ||
                    (e[11] & FAT12_ATTR_VOLUME_ID)) continue;
                if (e[0] == '.' && (e[1] == ' ' || e[1] == '.')) continue;
                return FS_ERR_NOT_EMPTY;
            }
        }
        rc = fat12_dev_get_fat_entry(volume->dev, &bpb, current, &next);
        if (rc != FS_OK) return rc;
        current = next;
    }
    if (visited > 4096u) return FS_ERR_INVALID;
    rc = block_core_read(volume->dev, ref.lba, 1u, g_fat12_work_sector);
    if (rc != FS_OK) return rc;
    g_fat12_work_sector[ref.offset] = FAT12_ENTRY_DELETED;
    rc = block_core_write(volume->dev, ref.lba, 1u, g_fat12_work_sector);
    if (rc != FS_OK) return rc;
    return fat12_dev_free_cluster_chain(volume->dev, &bpb, first_cluster);
}

static int fat12_unlink(const char* path) {
    uint32_t i;
    int rc;
    if (volume->secondary_rw) return fat_rw_remove(path, 0);

    if (volume->fat_bits != 12u || volume->dev == 0 || volume->dev->write == 0) {
        return FS_ERR_READ_ONLY;
    }

    rc = fat12_core_unlink_on_device(volume->dev, path);
    if (rc != FS_OK) {
        return rc;
    }

    for (i = 0u; i < FAT12_OPEN_FILE_CAP; ++i) {
        if (volume->open_files[i].used != 0u &&
            fat12_streq(volume->open_files[i].path, path) != 0) {
            volume->open_files[i].used = 0u;
            volume->open_files[i].path[0] = '\0';
        }
    }

    return FS_OK;
}

static int fat12_list_dir(const char* path, fs_dirent_t* entries, uint32_t cap, uint32_t* out_count) {
    uint32_t count = 0u;
    char lfn_name[FS_NAME_CAP];
    uint8_t lfn_valid = 0u;
    int rc;

    if (entries == 0 || out_count == 0) {
        return FS_ERR_INVALID;
    }

    uint32_t target_cluster = volume->cwd_cluster;
    if (path != 0 && path[0] != '\0' && fat12_streq(path, ".") == 0) {
        uint8_t is_dir = 0u;
        rc = fat12_resolve_path(path, &target_cluster, &is_dir);
        if (rc != FS_OK) {
            return rc;
        }
        if (!is_dir) {
            return FS_ERR_NOT_DIR;
        }
    }

    fat12_clear_names();
    lfn_name[0] = '\0';

    if (target_cluster == 0u) {
        uint32_t sector_index;
        uint32_t entry_index;

        for (sector_index = 0u; sector_index < volume->bpb.root_dir_sectors; ++sector_index) {
            rc = block_core_read(volume->dev, volume->bpb.root_dir_lba + sector_index, 1u, g_fat12_sector);
            if (rc != FS_OK) {
                return rc;
            }

            for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                const uint8_t* entry = g_fat12_sector + (entry_index * 32u);
                uint8_t first = entry[0];
                uint8_t attr = entry[11];

                if (first == FAT12_ENTRY_FREE) {
                    *out_count = count;
                    return FS_OK;
                }

                if (first == FAT12_ENTRY_DELETED) {
                    fat12_lfn_clear(lfn_name, &lfn_valid);
                    continue;
                }

                if (attr == FAT12_ATTR_LONG_NAME) {
                    fat12_lfn_read_entry(lfn_name, &lfn_valid, entry);
                    continue;
                }

                if ((attr & FAT12_ATTR_VOLUME_ID) != 0u) {
                    fat12_lfn_clear(lfn_name, &lfn_valid);
                    continue;
                }

                if (count >= cap || count >= FAT12_NAME_SLOTS) {
                    *out_count = count;
                    return FS_ERR_NO_SPACE;
                }

                fat12_copy_display_name(volume->names[count], entry, lfn_name, lfn_valid);
                fat12_lfn_clear(lfn_name, &lfn_valid);
                entries[count].name = volume->names[count];
                entries[count].type = ((attr & FAT12_ATTR_DIRECTORY) != 0u) ? FS_NODE_DIR : FS_NODE_FILE;
                ++count;
            }
        }
    } else {
        uint32_t current_cluster = target_cluster;
        uint32_t visited = 0u;
        fat_chain_walk_t walk = {current_cluster, 1u, 0u};
        while (current_cluster != FAT_CHAIN_END) {
            if (!fat12_valid_cluster(current_cluster) || ++visited > volume->cluster_count)
                return FS_ERR_INVALID;
            uint32_t sector_idx;
            uint32_t base_lba = fat12_cluster_to_lba(current_cluster);

            for (sector_idx = 0u; sector_idx < volume->bpb.sectors_per_cluster; ++sector_idx) {
                rc = block_core_read(volume->dev, base_lba + sector_idx, 1u, g_fat12_sector);
                if (rc != FS_OK) {
                    return rc;
                }

                uint32_t entry_index;
                for (entry_index = 0u; entry_index < 16u; ++entry_index) {
                    const uint8_t* entry = g_fat12_sector + (entry_index * 32u);
                    uint8_t first = entry[0];
                    uint8_t attr = entry[11];

                    if (first == FAT12_ENTRY_FREE) {
                        *out_count = count;
                        return FS_OK;
                    }

                    if (first == FAT12_ENTRY_DELETED) {
                        fat12_lfn_clear(lfn_name, &lfn_valid);
                        continue;
                    }

                    if (attr == FAT12_ATTR_LONG_NAME) {
                        fat12_lfn_read_entry(lfn_name, &lfn_valid, entry);
                        continue;
                    }

                    if ((attr & FAT12_ATTR_VOLUME_ID) != 0u) {
                        fat12_lfn_clear(lfn_name, &lfn_valid);
                        continue;
                    }

                    if (count >= cap || count >= FAT12_NAME_SLOTS) {
                        *out_count = count;
                        return FS_ERR_NO_SPACE;
                    }

                    fat12_copy_display_name(volume->names[count], entry, lfn_name, lfn_valid);
                    fat12_lfn_clear(lfn_name, &lfn_valid);
                    entries[count].name = volume->names[count];
                    entries[count].type = ((attr & FAT12_ATTR_DIRECTORY) != 0u) ? FS_NODE_DIR : FS_NODE_FILE;
                    ++count;
                }
            }
            current_cluster = fat_chain_advance(&walk, current_cluster);
        }
    }

    *out_count = count;
    return FS_OK;
}

static const vfs_driver_t g_fat12_driver = {
    fat12_init,
    fat12_get_cwd_path,
    fat12_change_dir,
    fat12_make_dir,
    fat12_list_dir,
    fat12_read_file,
    fat12_open,
    fat12_read,
    fat12_write,
    fat12_size,
    fat12_close,
    fat12_stat,
    fat12_fstat,
    fat12_unlink,
    fat12_rmdir
};

const vfs_driver_t* fat12_core_driver(void) {
    return &g_fat12_driver;
}
