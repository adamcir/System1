#include "fs_core.h"
#include "block_core.h"
#include "fat12_core.h"
#include "iso9660_core.h"
#include "posix.h"
#include "process_core.h"
#include "account_core.h"
#include "group_core.h"
#include "password_core.h"
#include "ramfs_core.h"
#include "vfs_core.h"
#include "mount_core.h"
#include "floppy_controller.h"
#include "floppy_boot.h"
#include "klog.h"
#include "paging.h"
#include "pseudo_fs.h"

static const vfs_driver_t* g_root_driver = 0;
static const vfs_driver_t* g_vfs_driver = 0;
static const vfs_driver_t* g_media_driver = 0;
static uint32_t g_boot_magic = 0u;
static uint32_t g_boot_info_ptr = 0u;

#define FS_FLOPPY_MAGIC 0x53314D47u
#define FS_MB2_BOOTLOADER_MAGIC 0x36D76289u
#define FS_MB2_TAG_TYPE_END 0u
#define FS_MB2_TAG_TYPE_MODULE 3u
#define FS_SYMLINK_PREFIX "S1SYMLINK:"
#define FS_SYMLINK_PREFIX_LEN 10u
#define FS_SYMLINK_MAX_DEPTH 8u

typedef enum {
    FS_MEDIA_NONE = 0,
    FS_MEDIA_FAT12 = 1,
    FS_MEDIA_ISO9660 = 2
} fs_media_kind_t;

typedef struct {
    uint32_t type;
    uint32_t size;
} fs_mb2_tag_t;

typedef struct {
    uint32_t type;
    uint32_t size;
    uint32_t mod_start;
    uint32_t mod_end;
} fs_mb2_module_tag_t;

static block_device_t g_boot_floppy_device;
static floppy_boot_info_t g_boot_floppy_info_copy;
static floppy_boot_info_t* g_boot_floppy_info = 0;
static uint32_t g_floppy_cache_sectors;
static uint8_t g_floppy_cache_stale;
static block_device_t g_mb2_module_device;
static uint32_t g_mb2_module_start = 0u;
static uint32_t g_mb2_module_size = 0u;
static fs_media_kind_t g_media_kind = FS_MEDIA_NONE;
static char g_symlink_buffer[FS_PATH_CAP + 16u];

int fs_core_to_errno(int rc) {
    if (rc == FS_OK) {
        return POSIX_OK;
    }

    if (rc == FS_ERR_NOT_FOUND) {
        return POSIX_ENOENT;
    }

    if (rc == FS_ERR_EXISTS) {
        return POSIX_EEXIST;
    }

    if (rc == FS_ERR_NOT_DIR) {
        return POSIX_ENOTDIR;
    }

    if (rc == FS_ERR_INVALID) {
        return POSIX_EINVAL;
    }

    if (rc == FS_ERR_NO_SPACE) {
        return POSIX_ENOSPC;
    }

    if (rc == FS_ERR_ACCESS) return POSIX_EACCES;
    if (rc == FS_ERR_BUSY) return POSIX_EBUSY;
    if (rc == FS_ERR_READ_ONLY) {
        return POSIX_EROFS;
    }

    if (rc == FS_ERR_IS_DIR) {
        return POSIX_EISDIR;
    }
    if (rc == FS_ERR_NOT_EMPTY) return POSIX_ENOTEMPTY;

    return POSIX_EIO;
}

static void fs_copy_bytes(uint8_t* dst, const uint8_t* src, uint32_t len) {
    uint32_t i;

    for (i = 0u; i < len; ++i) {
        dst[i] = src[i];
    }
}

static int fs_cached_floppy_read(block_device_t* dev, uint32_t lba, uint32_t count, void* buffer) {
    uint32_t i;
    uint8_t* out = (uint8_t*)buffer;
    floppy_boot_info_t* info = (floppy_boot_info_t*)dev->ctx;

    if (info == 0 || buffer == 0) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < count; ++i) {
        uint32_t current_lba = lba + i;
        uint8_t* dst = out + (i * 512u);

        if (current_lba < g_floppy_cache_sectors) {
            fs_copy_bytes(dst, (const uint8_t*)(uintptr_t)info->floppy_image_addr + current_lba * 512u, 512u);
            continue;
        }

        if (current_lba == 0u) {
            fs_copy_bytes(dst, (const uint8_t*)(uintptr_t)info->boot_sector_addr, 512u);
            continue;
        }

        if (current_lba >= info->fat_lba && current_lba < (info->fat_lba + info->fat_sectors)) {
            uint32_t offset = (current_lba - info->fat_lba) * 512u;
            fs_copy_bytes(dst, (const uint8_t*)((uintptr_t)info->fat_addr + offset), 512u);
            continue;
        }

        if (current_lba >= info->root_lba && current_lba < (info->root_lba + info->root_sectors)) {
            uint32_t offset = (current_lba - info->root_lba) * 512u;
            fs_copy_bytes(dst, (const uint8_t*)((uintptr_t)info->root_dir_addr + offset), 512u);
            continue;
        }

        {
            int rc = floppy_controller_read_drive(info->boot_drive, dst, current_lba);
            if (rc != FS_OK) {
                return rc;
            }
        }
    }

    return FS_OK;
}

static int fs_cached_floppy_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* buffer) {
    uint32_t i;
    const uint8_t* in = (const uint8_t*)buffer;
    floppy_boot_info_t* info = (floppy_boot_info_t*)dev->ctx;

    if (info == 0 || buffer == 0) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < count; ++i) {
        uint32_t current_lba = lba + i;
        const uint8_t* src = in + (i * 512u);
        int rc;

        /* Write-through: compare cached sectors before overwriting. A media
         * swap or external change must not silently overwrite different data.
         * This is a consistency check, not a unique physical-disk identifier. */
        if (current_lba < g_floppy_cache_sectors) {
            uint8_t physical[512];
            const uint8_t* cached = (const uint8_t*)(uintptr_t)info->floppy_image_addr + current_lba * 512u;
            if (g_floppy_cache_stale) return FS_ERR_BUSY;
            rc = floppy_controller_read_drive(info->boot_drive, physical, current_lba);
            if (rc != FS_OK) return rc;
            for (uint32_t j = 0u; j < 512u; ++j) {
                if (physical[j] != cached[j]) {
                    g_floppy_cache_stale = 1u;
                    klog_status("fat12", "Media changed; cached writes disabled, LBA", (int)current_lba);
                    return FS_ERR_BUSY;
                }
            }
        }
        /* Never publish a new cached sector until the physical driver
         * confirms the write. Swap tail is not cached. */
        rc = floppy_controller_write_drive(info->boot_drive, src, current_lba);
        if (rc != FS_OK) return rc;

        if (current_lba < g_floppy_cache_sectors) {
            fs_copy_bytes((uint8_t*)(uintptr_t)info->floppy_image_addr + current_lba * 512u, src, 512u);
            fat12_core_invalidate_ram_index();
        }
        if (current_lba == 0u && info->boot_sector_addr != 0u) {
            fs_copy_bytes((uint8_t*)(uintptr_t)info->boot_sector_addr, src, 512u);
        } else if (current_lba >= info->fat_lba && current_lba < (info->fat_lba + info->fat_sectors)) {
            uint32_t offset = (current_lba - info->fat_lba) * 512u;
            fs_copy_bytes((uint8_t*)((uintptr_t)info->fat_addr + offset), src, 512u);
        } else if (current_lba >= info->root_lba && current_lba < (info->root_lba + info->root_sectors)) {
            uint32_t offset = (current_lba - info->root_lba) * 512u;
            fs_copy_bytes((uint8_t*)((uintptr_t)info->root_dir_addr + offset), src, 512u);
        }
    }

    return FS_OK;
}
static int fs_memory_module_read(block_device_t* dev, uint32_t lba, uint32_t count, void* buffer) {
    uint32_t offset;
    uint32_t len;
    (void)dev;

    if (buffer == 0 || count == 0u) {
        return FS_ERR_INVALID;
    }

    offset = lba * 512u;
    len = count * 512u;
    if (offset >= g_mb2_module_size || len > (g_mb2_module_size - offset)) {
        return FS_ERR_INVALID;
    }

    fs_copy_bytes((uint8_t*)buffer, (const uint8_t*)((uintptr_t)g_mb2_module_start + offset), len);
    return FS_OK;
}

/* Only the Multiboot2 module explicitly named 'rootfs' may be mounted.
 * Other module records are native SMOD binaries, not disk images.
 */
static int fs_install_mb2_module_device(void) {
    uint32_t total, offset;
    const uint8_t* info;
    uintptr_t limit = paging_identity_limit();
    if (g_boot_magic != FS_MB2_BOOTLOADER_MAGIC ||
        !g_boot_info_ptr || g_boot_info_ptr >= limit ||
        limit - g_boot_info_ptr < 16u) return FS_ERR_INVALID;
    info = (const uint8_t*)(uintptr_t)g_boot_info_ptr;
    total = *(const uint32_t*)info;
    if (total < 16u || total > 65536u || total > limit - g_boot_info_ptr)
        return FS_ERR_INVALID;
    offset = 8u;
    while (offset <= total - 8u) {
        const fs_mb2_tag_t* tag = (const fs_mb2_tag_t*)(info + offset);
        uint32_t step;
        if (tag->size < 8u || tag->size > total - offset) break;
        if (tag->type == FS_MB2_TAG_TYPE_END) break;
        if (tag->type == FS_MB2_TAG_TYPE_MODULE &&
            tag->size >= sizeof(fs_mb2_module_tag_t) + 7u) {
            const fs_mb2_module_tag_t* mod = (const fs_mb2_module_tag_t*)tag;
            const char* name = (const char*)tag + sizeof(fs_mb2_module_tag_t);
            uint32_t begin = mod->mod_start, last = mod->mod_end;
            if (name[0] == 'r' && name[1] == 'o' && name[2] == 'o' &&
                name[3] == 't' && name[4] == 'f' && name[5] == 's' &&
                name[6] == '\0' && last > begin && begin < limit &&
                last <= limit && last - begin >= 2048u) {
                g_mb2_module_start = begin;
                g_mb2_module_size = last - begin;
                g_mb2_module_device.sector_size = 512u;
                g_mb2_module_device.sector_count = g_mb2_module_size / 512u;
                g_mb2_module_device.ctx = 0;
                g_mb2_module_device.read = fs_memory_module_read;
                g_mb2_module_device.write = 0;
                block_core_set_root_device(&g_mb2_module_device);
                return FS_OK;
            }
        }
        if (tag->size > 0xfffffff8u) break;
        step = (tag->size + 7u) & ~7u;
        if (step > total - offset) break;
        offset += step;
    }
    return FS_ERR_NOT_FOUND;
}

static void fs_install_bootmedia_device(void) {
    if (fs_install_mb2_module_device() == FS_OK) {
        return;
    }

    if (g_boot_magic != FS_FLOPPY_MAGIC || g_boot_info_ptr == 0u) {
        return;
    }

    fs_copy_bytes((uint8_t*)&g_boot_floppy_info_copy,
                  (const uint8_t*)(uintptr_t)g_boot_info_ptr, sizeof(g_boot_floppy_info_copy));
    g_boot_floppy_info = &g_boot_floppy_info_copy;
    floppy_controller_reset();
    g_floppy_cache_sectors = 0u;
    g_floppy_cache_stale = 0u;
    if (g_boot_floppy_info->boot_drive > 1u) return;
    if (g_boot_floppy_info->floppy_image_addr == FLOPPY_CACHE_BASE &&
        g_boot_floppy_info->extended_kib >= FLOPPY_CACHE_MIN_KIB &&
        paging_identity_limit() >= FLOPPY_CACHE_BASE + FLOPPY_CACHE_BYTES) {
        const uint8_t* bpb = (const uint8_t*)(uintptr_t)FLOPPY_CACHE_BASE;
        uint32_t total = (uint32_t)bpb[19] | (uint32_t)bpb[20] << 8;
        if (!total) total = (uint32_t)bpb[32] | (uint32_t)bpb[33] << 8 |
                            (uint32_t)bpb[34] << 16 | (uint32_t)bpb[35] << 24;
        if (total && total <= 2880u && bpb[510] == 0x55u && bpb[511] == 0xaau)
            g_floppy_cache_sectors = total;
    }
    if (g_floppy_cache_sectors)
        klog_status("fat12", "RAM-cached volume sectors", (int)g_floppy_cache_sectors);
    else klog_info("fat12", "Streaming physical floppy sectors (no full cache)");
    g_boot_floppy_device.sector_size = 512u;
    g_boot_floppy_device.sector_count = 2880u;
    g_boot_floppy_device.ctx = g_boot_floppy_info;
    g_boot_floppy_device.read = fs_cached_floppy_read;
    g_boot_floppy_device.write = fs_cached_floppy_write;
    /* Make the raw device and mounted root share the same block object.
     * This keeps alias writes coherent, and the mount layer can detect
     * attempts to mount the same disk twice. */
    char device_name[] = "fd0";
    device_name[2] += (char)g_boot_floppy_info->boot_drive;
    block_device_t* registered = block_core_find_device(device_name);
    if (registered) {
        *registered = g_boot_floppy_device;
        block_core_set_root_device(registered);
    } else block_core_set_root_device(&g_boot_floppy_device);
}

static int fs_mount_media_driver(const vfs_driver_t* driver) {
    int rc;

    if (driver == 0 || driver->init == 0) {
        return FS_ERR_INVALID;
    }

    rc = driver->init();
    if (rc != FS_OK) {
        return rc;
    }

    g_media_driver = driver;
    return FS_OK;
}

static int fs_probe_block_root(block_device_t* dev) {
    int rc;

    g_media_kind = FS_MEDIA_NONE;
    g_media_driver = 0;

    if (dev == 0) {
        return FS_ERR_NOT_FOUND;
    }

    rc = fat12_core_mount(dev);
    if (rc == FS_OK) {
        rc = fs_mount_media_driver(fat12_core_driver());
        if (rc == FS_OK) {
            g_media_kind = FS_MEDIA_FAT12;
        }
        return rc;
    }

#if !defined(SYSTEM1_FLOPPY_BOOT)
    rc = iso9660_core_mount(dev);
    if (rc == FS_OK) {
        rc = fs_mount_media_driver(iso9660_core_driver());
        if (rc == FS_OK) {
            g_media_kind = FS_MEDIA_ISO9660;
        }
        return rc;
    }
#endif

    return FS_ERR_NOT_FOUND;
}

static void fs_copy_name(char* dst, uint32_t cap, const char* src) {
    uint32_t i = 0u;

    if (dst == 0 || cap == 0u) {
        return;
    }

    if (src == 0) {
        dst[0] = '\0';
        return;
    }

    while (src[i] != '\0' && (i + 1u) < cap) {
        dst[i] = src[i];
        ++i;
    }

    dst[i] = '\0';
}

static int fs_streq_local(const char* a, const char* b) {
    uint32_t i = 0u;

    if (a == 0 || b == 0) {
        return 0;
    }

    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        ++i;
    }

    return (int)(a[i] == '\0' && b[i] == '\0');
}

int fs_core_normalize_path(const char* cwd, const char* path, char* out, uint32_t out_cap) {
    char temp[FS_PATH_CAP];
    uint32_t len = 0u;
    const char* cursor;

    if (path == 0 || path[0] == '\0' || out == 0 || out_cap < 2u) {
        return FS_ERR_INVALID;
    }

    if (path[0] == '/') {
        temp[0] = '\0';
        cursor = path;
        while (*cursor == '/') {
            ++cursor;
        }
    } else {
        fs_copy_name(temp, FS_PATH_CAP, (cwd == 0 || cwd[0] == '\0') ? "/" : cwd);
        cursor = path;
    }

    while (temp[len] != '\0') {
        ++len;
    }

    while (*cursor != '\0') {
        char comp[FS_NAME_CAP];
        uint32_t comp_len = 0u;

        while (*cursor != '\0' && *cursor != '/') {
            if (comp_len + 1u >= FS_NAME_CAP) {
                return FS_ERR_INVALID;
            }
            char ch = *cursor++;
            /* FAT/ISO names use canonical lowercase for permission records.
               Virtual mounts own their namespace: ttyS0 must remain ttyS0. */
            if (g_media_kind != FS_MEDIA_NONE && !pseudo_fs_is_path(temp) &&
                ch >= 'A' && ch <= 'Z') ch += 'a'-'A';
            comp[comp_len++] = ch;
        }
        comp[comp_len] = '\0';
        while (*cursor == '/') {
            ++cursor;
        }

        if (comp_len == 0u || fs_streq_local(comp, ".") != 0) {
            continue;
        }

        if (fs_streq_local(comp, "..") != 0) {
            while (len > 1u && temp[len - 1u] != '/') {
                --len;
            }
            if (len > 1u) {
                --len;
            }
            temp[len] = '\0';
            continue;
        }

        if (len == 0u) {
            if (len + 1u >= FS_PATH_CAP) {
                return FS_ERR_INVALID;
            }
            temp[len++] = '/';
        } else if (len == 1u && temp[0] == '/') {
        } else {
            if (len + 1u >= FS_PATH_CAP) {
                return FS_ERR_INVALID;
            }
            temp[len++] = '/';
        }

        for (uint32_t i = 0u; i < comp_len; ++i) {
            if (len + 1u >= FS_PATH_CAP) {
                return FS_ERR_INVALID;
            }
            temp[len++] = comp[i];
        }
        temp[len] = '\0';
    }

    if (temp[0] == '\0') {
        out[0] = '/';
        out[1] = '\0';
    } else {
        if (len + 1u > out_cap) {
            return FS_ERR_INVALID;
        }
        fs_copy_name(out, out_cap, temp);
    }

    return FS_OK;
}

static int fs_raw_readlink(const char* full_path, char* buffer, uint32_t cap, uint32_t* out_size) {
    fs_stat_t st;
    uint32_t size = 0u;
    uint32_t i;
    int rc;

    if (full_path == 0 || buffer == 0 || cap == 0u || out_size == 0 ||
        g_root_driver == 0 || g_vfs_driver->stat == 0 || g_vfs_driver->read_file == 0) {
        return FS_ERR_INVALID;
    }

    rc = g_vfs_driver->stat(full_path, &st);
    if (rc != FS_OK) {
        return rc;
    }
    if ((st.mode & FS_MODE_FILE) == 0u || st.size <= FS_SYMLINK_PREFIX_LEN ||
        st.size >= (uint32_t)sizeof(g_symlink_buffer)) {
        return FS_ERR_INVALID;
    }

    rc = g_vfs_driver->read_file(full_path, g_symlink_buffer,
                                  (uint32_t)sizeof(g_symlink_buffer), &size);
    if (rc != FS_OK) {
        return rc;
    }
    if (size <= FS_SYMLINK_PREFIX_LEN) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < FS_SYMLINK_PREFIX_LEN; ++i) {
        if (g_symlink_buffer[i] != FS_SYMLINK_PREFIX[i]) {
            return FS_ERR_INVALID;
        }
    }

    size -= FS_SYMLINK_PREFIX_LEN;
    if (size + 1u > cap) {
        return FS_ERR_NO_SPACE;
    }

    for (i = 0u; i < size; ++i) {
        char ch = g_symlink_buffer[FS_SYMLINK_PREFIX_LEN + i];
        if (ch == '\n' || ch == '\r' || ch == '\0') {
            size = i;
            break;
        }
        buffer[i] = ch;
    }
    buffer[size] = '\0';
    *out_size = size;
    return FS_OK;
}

static int fs_parent_path(const char* path, char* out, uint32_t cap) {
    uint32_t len = 0u;
    uint32_t cut;

    if (path == 0 || out == 0 || cap < 2u || path[0] != '/') {
        return FS_ERR_INVALID;
    }

    while (path[len] != '\0') {
        ++len;
    }
    if (len <= 1u) {
        out[0] = '/';
        out[1] = '\0';
        return FS_OK;
    }

    cut = len;
    while (cut > 1u && path[cut - 1u] != '/') {
        --cut;
    }
    if (cut <= 1u) {
        out[0] = '/';
        out[1] = '\0';
        return FS_OK;
    }

    --cut;
    if (cut + 1u > cap) {
        return FS_ERR_NO_SPACE;
    }

    for (len = 0u; len < cut; ++len) {
        out[len] = path[len];
    }
    out[cut] = '\0';
    return FS_OK;
}

static int fs_resolve_final_symlink(const char* full_path, char* out, uint32_t cap) {
    char current[FS_PATH_CAP];
    char target[FS_PATH_CAP];
    char parent[FS_PATH_CAP];
    uint32_t target_size = 0u;
    uint32_t depth;
    int rc;

    fs_copy_name(current, FS_PATH_CAP, full_path);

    for (depth = 0u; depth < FS_SYMLINK_MAX_DEPTH; ++depth) {
        rc = fs_raw_readlink(current, target, FS_PATH_CAP, &target_size);
        if (rc != FS_OK) {
            fs_copy_name(out, cap, current);
            return FS_OK;
        }

        if (target_size == 0u) {
            return FS_ERR_INVALID;
        }

        if (target[0] == '/') {
            rc = fs_core_normalize_path("/", target, current, FS_PATH_CAP);
        } else {
            rc = fs_parent_path(current, parent, FS_PATH_CAP);
            if (rc == FS_OK) {
                rc = fs_core_normalize_path(parent, target, current, FS_PATH_CAP);
            }
        }
        if (rc != FS_OK) {
            return rc;
        }
    }

    return FS_ERR_INVALID;
}

/* FAT12 does not store POSIX metadata. A bounded, path-keyed side table
 * persists explicit ownership/mode changes and newly created objects. */
#if defined(SYSTEM1_FLOPPY_BOOT)
#define PERM_CAP 28u /* 3956 bytes: fits FAT12's 4096-byte write buffer. */
#else
#define PERM_CAP 128u
#endif
#define PERM_FILE "/etc/perms"
typedef struct { char path[FS_PATH_CAP]; system1_file_perm_t value; } perm_record_t;
typedef struct { uint32_t magic; perm_record_t records[PERM_CAP]; uint8_t digest[32]; } perm_db_t;
static perm_db_t perms;
static int perms_ready;
static int fs_path_under(const char* path,const char* dir) {
    while(*dir && *dir==*path){++dir;++path;}
    return !*dir && (!*path||*path=='/');
}
static int fs_safe_path(const char* path) {
    const char*p;
    for(p=path;*p;++p){
        if((unsigned char)*p<32u||*p=='\\'||*p=='~')return 0;
        if(*p==' '||(*p=='.'&&(!p[1]||p[1]=='/')))return 0;
    }
    return 1;
}
static int private_system(const char* path) {
    return fs_streq_local(path,"/etc/shadow")||fs_streq_local(path,"/etc/authseed")||
           fs_streq_local(path,"/etc/groups")||fs_streq_local(path,PERM_FILE)||
           fs_streq_local(path,"/etc/authmode");
}
static int protected_write(const char* path) {
    return fs_path_under(path,"/etc")||fs_path_under(path,"/bin")||fs_path_under(path,"/sbin")||
           fs_path_under(path,"/boot")||fs_path_under(path,"/proc")||
           fs_path_under(path,"/dev")||fs_streq_local(path,"/")||fs_streq_local(path,"/home");
}
int fs_core_store_metadata(const char* path,const void* data,uint32_t size) {
    uint32_t node,wrote=0;int rc;
    if(!fs_streq_local(path,"/etc/shadow")&&!fs_streq_local(path,"/etc/groups")&&!fs_streq_local(path,PERM_FILE))
        return FS_ERR_ACCESS;
    if(!g_root_driver||!g_vfs_driver->open||!g_vfs_driver->write)return FS_ERR_READ_ONLY;
    rc=g_vfs_driver->open(path,FS_O_WRONLY|FS_O_CREAT|FS_O_TRUNC,&node);
    if(rc!=FS_OK)return rc;
    rc=g_vfs_driver->write(node,0,(const char*)data,size,&wrote);
    (void)g_vfs_driver->close(node);
    return rc==FS_OK&&wrote!=size?FS_ERR_INVALID:rc;
}
int fs_core_store_shadow(const void* data,uint32_t size){return fs_core_store_metadata("/etc/shadow",data,size);}
void fs_core_perm_init(void){
    fs_stat_t st;uint32_t i,n=0;uint8_t hash[32];int rc;
    perms_ready=0;
    rc=fs_core_stat(PERM_FILE,&st);
    if(rc==FS_ERR_NOT_FOUND){password_wipe(&perms,sizeof(perms));perms.magic=0x31504d53u;perms_ready=1;return;}
    if(rc!=FS_OK||st.size!=sizeof(perms)||fs_core_read_file(PERM_FILE,(char*)&perms,sizeof(perms),&n)!=FS_OK||n!=sizeof(perms))return;
    password_sha256(&perms,sizeof(perms)-32u,hash);
    for(i=0;i<32u;++i)if(hash[i]!=perms.digest[i])return;
    if(perms.magic!=0x31504d53u)return;
    for(i=0;i<PERM_CAP;++i){
        perm_record_t*r=&perms.records[i];
        if(r->path[FS_PATH_CAP-1]||(r->path[0]&&r->path[0]!='/')||(r->value.mode&~0777u))return;
    }
    perms_ready=1;
}
static int perm_save(void){
    if(!fs_core_is_writable())return FS_ERR_READ_ONLY;
    password_sha256(&perms,sizeof(perms)-32u,perms.digest);
    return fs_core_store_metadata(PERM_FILE,&perms,sizeof(perms));
}
static perm_record_t* perm_find(const char* path,int create){
    uint32_t i;perm_record_t*free_record=0;
    for(i=0;i<PERM_CAP;++i){
        perm_record_t*r=&perms.records[i];
        if(!r->path[0]){if(!free_record)free_record=r;}
        else if(fs_streq_local(path,r->path))return r;
    }
    return create?free_record:0;
}
static int raw_stat(const char*path,fs_stat_t*st){
    return pseudo_fs_is_path(path)?pseudo_fs_stat(path,st):
           g_root_driver&&g_vfs_driver->stat?g_vfs_driver->stat(path,st):FS_ERR_INVALID;
}
static void perm_value(const char*path,uint32_t type,system1_file_perm_t*out){
    perm_record_t*r=perms_ready?perm_find(path,0):0;
    uint32_t n=0;int dir=(type&0170000u)==FS_MODE_DIR;
    if (mount_core_contains(path)) {
        out->uid = 0u; out->gid = group_core_gid(0u);
        while (path[n]) ++n;
        out->mode = dir ? 0500u : (n >= 4u && fs_streq_local(path + n - 4u, ".prg")) ? 0500u : 0400u;
        if (mount_core_writable(path)) out->mode |= 0200u;
        return;
    }
    if(r){*out=r->value;return;}
    out->uid=account_core_home_owner(path);
    out->gid=group_core_gid(out->uid);
    out->mode=dir?0755u:0644u;
    while(path[n])++n;
    if(!dir&&n>=4u&&fs_streq_local(path+n-4u,".prg"))out->mode=0755u;
    if(out->uid||fs_path_under(path,"/root"))out->mode=dir?0700u:0600u;
    if(private_system(path))out->mode=0600u;
    if(fs_path_under(path,"/dev")&&!dir){
        out->mode=0600u;
        if(fs_streq_local(path,"/dev/null")||fs_streq_local(path,"/dev/zero"))out->mode=0666u;
        if(fs_streq_local(path,"/dev/rtc0"))out->mode=0444u;
    }
}
static int perm_check_one(const char*path,uint32_t type,uint32_t bits){
    system1_file_perm_t v;uint32_t uid=process_core_current()->uid,shift;
    perm_value(path,type,&v);
    if(uid==0u)return !(bits&1u)||((type&0170000u)==FS_MODE_DIR)||(v.mode&0111u);
    if(!perms_ready||uid==SYSTEM1_UID_NONE||!fs_safe_path(path)||private_system(path))return 0;
    if((bits&2u)&&protected_write(path)&&!fs_streq_local(path,"/dev/null")&&!fs_streq_local(path,"/dev/zero"))return 0;
    shift=uid==v.uid?6u:group_core_member(uid,v.gid)?3u:0u;
    return (((v.mode>>shift)&bits)==bits);
}
/* Every directory component must be searchable; parent write+search is
 * required for creation and unlink. Symlinks are resolved before opening. */
static int perm_walk(const char*path,uint32_t bits,int parent_only){
    char prefix[FS_PATH_CAP];uint32_t i=0;fs_stat_t st;
    if(process_core_current()->uid==0u && !(bits&1u))return 1;
    if(process_core_current()->uid!=0u && (!perms_ready||!fs_safe_path(path)))return 0;
    fs_copy_name(prefix,sizeof(prefix),path);
    if(!perm_check_one("/",FS_MODE_DIR,1u))return 0;
    while(prefix[i])++i;
    if(parent_only){
        if(protected_write(path)&&process_core_current()->uid!=0u)return 0;
        while(i>1u&&prefix[i-1]!='/')--i;
        prefix[i>1u?i-1u:1u]=0;
    }
    for(i=1u;prefix[i];++i)if(prefix[i]=='/'){
        prefix[i]=0;
        if(raw_stat(prefix,&st)!=FS_OK||!perm_check_one(prefix,st.mode,1u)){prefix[i]='/';return 0;}
        prefix[i]='/';
    }
    if(!bits)return !private_system(prefix)||process_core_current()->uid==0u;
    if(raw_stat(prefix,&st)!=FS_OK)return 0;
    return perm_check_one(prefix,st.mode,bits);
}
static int fs_user_allowed(const char*path,int write,int listing){
    return perm_walk(path,write?2u:listing?5u:4u,0);
}
static int perm_record(const char*path,const system1_file_perm_t*value){
    perm_record_t*r,old;int rc;
    if(!perms_ready)return FS_ERR_ACCESS;
    if(!fs_core_is_writable())return FS_ERR_READ_ONLY;
    r=perm_find(path,1);if(!r)return FS_ERR_NO_SPACE;
    old=*r;fs_copy_name(r->path,sizeof(r->path),path);r->value=*value;
    rc=perm_save();if(rc!=FS_OK){*r=old;perms_ready=0;}return rc;
}
static int perm_new(const char*path,uint32_t mode){
    system1_file_perm_t v;
    if (mount_core_contains(path)) return FS_OK;
    if(!perms_ready)return process_core_current()->uid==0u?FS_OK:FS_ERR_ACCESS;
    v.uid=process_core_current()->uid;v.gid=group_core_gid(v.uid);v.mode=mode;
    return perm_record(path,&v);
}
static int perm_remove(const char*path){
    if (mount_core_contains(path)) return FS_OK;
    perm_record_t*r=perm_find(path,0);if(!r)return FS_OK;
    password_wipe(r,sizeof(*r));if(perm_save()!=FS_OK){perms_ready=0;return FS_ERR_INVALID;}return FS_OK;
}
static int perm_resolve(const char*path,char*resolved,fs_stat_t*st){
    char full[FS_PATH_CAP];int rc=fs_core_normalize_path(fs_core_get_cwd_path(),path,full,sizeof(full));
    if(rc!=FS_OK)return rc;
    if(!perm_walk(full,0u,0))return FS_ERR_ACCESS;
    rc=fs_resolve_final_symlink(full,resolved,FS_PATH_CAP);if(rc!=FS_OK)return rc;
    if(!perm_walk(resolved,0u,0))return FS_ERR_ACCESS;
    return raw_stat(resolved,st);
}
int fs_core_get_perm(const char*path,system1_file_perm_t*out){
    char resolved[FS_PATH_CAP];fs_stat_t st;int rc=perm_resolve(path,resolved,&st);
    if(rc!=FS_OK)return rc;
    perm_value(resolved,st.mode,out);return FS_OK;
}
int fs_core_get_lperm(const char*path,system1_file_perm_t*out){
    char full[FS_PATH_CAP];fs_stat_t st;
    int rc=fs_core_normalize_path(fs_core_get_cwd_path(),path,full,sizeof(full));
    if(rc!=FS_OK)return rc;
    if(!perm_walk(full,0u,0))return FS_ERR_ACCESS;
    rc=raw_stat(full,&st);
    if(rc!=FS_OK)return rc;
    perm_value(full,st.mode,out);
    return FS_OK;
}
int fs_core_access(const char*path,uint32_t bits){
    char resolved[FS_PATH_CAP];fs_stat_t st;int rc=perm_resolve(path,resolved,&st);
    if(rc!=FS_OK)return rc;
    if(!perm_walk(resolved,bits,0))return FS_ERR_ACCESS;
    if (bits & 2u) {
        if (mount_core_contains(resolved)) {
            if (!mount_core_writable(resolved)) return FS_ERR_READ_ONLY;
        } else if (!pseudo_fs_is_path(resolved) && !fs_core_is_writable()) return FS_ERR_ACCESS;
    }
    return FS_OK;
}
int fs_core_chmod(const char*path,uint32_t mode){
    char resolved[FS_PATH_CAP];fs_stat_t st;system1_file_perm_t v;int rc;
    if(mode&~0777u)return FS_ERR_INVALID;
    rc=perm_resolve(path,resolved,&st);if(rc!=FS_OK)return rc;
    if(pseudo_fs_is_path(resolved)||private_system(resolved))return FS_ERR_ACCESS;
    if(mount_core_contains(resolved))return FS_ERR_READ_ONLY;
    perm_value(resolved,st.mode,&v);
    if(process_core_current()->uid!=0u&&(process_core_current()->uid!=v.uid||protected_write(resolved)))return FS_ERR_ACCESS;
    v.mode=mode;return perm_record(resolved,&v);
}
int fs_core_chown(const char*path,uint32_t uid,uint32_t gid){
    char resolved[FS_PATH_CAP];fs_stat_t st;system1_file_perm_t v;uint32_t me=process_core_current()->uid;int rc;
    rc=perm_resolve(path,resolved,&st);if(rc!=FS_OK)return rc;
    if(pseudo_fs_is_path(resolved)||private_system(resolved))return FS_ERR_ACCESS;
    if(mount_core_contains(resolved))return FS_ERR_READ_ONLY;
    perm_value(resolved,st.mode,&v);
    if(uid!=SYSTEM1_ID_KEEP&&uid!=v.uid&&me!=0u)return FS_ERR_ACCESS;
    if(gid!=SYSTEM1_ID_KEEP&&!group_core_exists(gid))return FS_ERR_INVALID;
    if(me!=0u&&(me!=v.uid||protected_write(resolved)||(gid!=SYSTEM1_ID_KEEP&&!group_core_member(me,gid))))return FS_ERR_ACCESS;
    if(uid!=SYSTEM1_ID_KEEP)v.uid=uid;
    if(gid!=SYSTEM1_ID_KEEP)v.gid=gid;
    return perm_record(resolved,&v);
}

int fs_core_mount(const char* device, const char* path, int writable) {
    char full[FS_PATH_CAP];
    int rc;
    if (process_core_current()->uid != 0u) return FS_ERR_ACCESS;
    if (!device || !path) return FS_ERR_INVALID;
    if (fs_path_under(device, "/dev") && device[4] == '/') device += 5;
    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full, sizeof(full));
    if (rc != FS_OK) return rc;
    return mount_core_add(device, full, writable);
}

int fs_core_umount(const char* path) {
    char full[FS_PATH_CAP];
    int rc;
    if (process_core_current()->uid != 0u) return FS_ERR_ACCESS;
    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full, sizeof(full));
    if (rc != FS_OK) return rc;
    return mount_core_remove(full);
}

int fs_core_init_ramfs(void) {
    int rc;

    g_root_driver = 0;
    g_vfs_driver = mount_core_driver();
    g_media_driver = 0;
    g_media_kind = FS_MEDIA_NONE;
    rc = ramfs_core_init();
    if (rc != FS_OK) {
        return rc;
    }

    g_root_driver = ramfs_core_driver();
    mount_core_set_root(g_root_driver);
    ramfs_core_clear_dirty();
    return FS_OK;
}

int fs_core_mount_boot_media(void) {
    block_device_t* root_device;
    int rc;

    if (g_root_driver != ramfs_core_driver()) {
        return FS_ERR_INVALID;
    }

    fs_install_bootmedia_device();
    root_device = block_core_get_root_device();

    rc = fs_probe_block_root(root_device);
    if (rc != FS_OK) {
        g_media_driver = 0;
        g_media_kind = FS_MEDIA_NONE;
        return FS_ERR_NOT_FOUND;
    }

    /*
     * RAMFS is only the bootstrap/fallback root. Once a physical filesystem
     * is available, it becomes the active root directly. This avoids metadata
     * mirroring and makes writes visible on writable media immediately.
     */
    if (g_floppy_cache_sectors && g_media_kind == FS_MEDIA_FAT12 &&
        g_boot_floppy_info->fat_lba < g_floppy_cache_sectors &&
        g_boot_floppy_info->fat_sectors <= g_floppy_cache_sectors - g_boot_floppy_info->fat_lba) {
        const uint8_t* fat = (const uint8_t*)(uintptr_t)FLOPPY_CACHE_BASE +
                             g_boot_floppy_info->fat_lba * 512u;
        rc = fat12_core_enable_ram_index(fat, g_boot_floppy_info->fat_sectors * 512u);
        klog_info("fat12", rc == FS_OK ? "FAT cluster and directory lookup indexes ready" :
                                        "FAT index unavailable; using cached sectors");
    }
    g_root_driver = g_media_driver;
    mount_core_set_root(g_root_driver);
    process_core_set_cwd(process_core_current(), "/");
    return FS_OK;
}

int fs_core_init(void) {
    int rc;

    rc = fs_core_init_ramfs();
    if (rc != FS_OK) {
        return rc;
    }

    /*
     * Physical media is optional. Callers using the legacy fs_init() API get
     * a working RAMFS even when no FAT12/ISO9660 filesystem is available.
     */
    (void)fs_core_mount_boot_media();
    return FS_OK;
}

void fs_core_set_boot_context(uint32_t boot_magic, uint32_t boot_info_ptr) {
    g_boot_magic = boot_magic;
    g_boot_info_ptr = boot_info_ptr;
    (void)g_boot_magic;
    (void)g_boot_info_ptr;
}

uint8_t fs_core_has_pending_changes(void) {
    return 0u;
}

int fs_core_shutdown(uint8_t write_changes) {
    return write_changes ? mount_core_flush_all() : FS_OK;
}

const char* fs_core_get_cwd_path(void) {
    process_t* current = process_core_current();

    if (current != 0 && current->cwd[0] != '\0') {
        return current->cwd;
    }

    if (g_root_driver == 0 || g_vfs_driver->get_cwd_path == 0) {
        return "/";
    }

    return g_vfs_driver->get_cwd_path();
}

int fs_core_change_dir(const char* path) {
    char full_path[FS_PATH_CAP];
    char resolved[FS_PATH_CAP];
    int rc;

    if (g_root_driver == 0 || g_vfs_driver->change_dir == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (!perm_walk(full_path,1u,0)) return FS_ERR_ACCESS;
    rc = fs_resolve_final_symlink(full_path, resolved, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (!perm_walk(resolved,1u,0)) return FS_ERR_ACCESS;
    rc = pseudo_fs_is_path(resolved) ?
         pseudo_fs_change_dir(resolved) : g_vfs_driver->change_dir(resolved);
    if (rc != FS_OK) {
        return rc;
    }

    process_core_set_cwd(process_core_current(), resolved);
    return FS_OK;
}

int fs_core_make_dir(const char* path) {
    char full_path[FS_PATH_CAP];
    int rc;

    if (g_root_driver == 0 || g_vfs_driver->make_dir == 0) {
        return FS_ERR_READ_ONLY;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }
    if (!perm_walk(full_path,3u,1)) return FS_ERR_ACCESS;

    if (pseudo_fs_is_path(full_path)) return FS_ERR_READ_ONLY;
    rc=g_vfs_driver->make_dir(full_path);
    if(rc==FS_OK && (rc=perm_new(full_path,0755u))!=FS_OK && g_vfs_driver->rmdir)
        (void)g_vfs_driver->rmdir(full_path);
    return rc;
}

int fs_core_list_dir(const char* path, fs_dirent_t* entries, uint32_t cap, uint32_t* out_count) {
    char full_path[FS_PATH_CAP];
    int rc;

    if (g_root_driver == 0 || g_vfs_driver->list_dir == 0) {
        return FS_ERR_INVALID;
    }

    if (path == 0 || path[0] == '\0') {
        path = ".";
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (!fs_user_allowed(full_path,0,1)) return FS_ERR_ACCESS;
    if (pseudo_fs_is_path(full_path)) return pseudo_fs_list_dir(full_path, entries, cap, out_count);
    rc = g_vfs_driver->list_dir(full_path, entries, cap, out_count);
    if (rc == FS_OK) {
        uint32_t i;
        for (i = 0u; i < *out_count; ++i) {
            char child[FS_PATH_CAP];
            char link_target[FS_PATH_CAP];
            uint32_t link_size = 0u;
            uint32_t base_len = 0u;
            uint32_t name_len = 0u;
            uint32_t j;

            while (full_path[base_len] != '\0') {
                ++base_len;
            }
            while (entries[i].name[name_len] != '\0') {
                ++name_len;
            }

            if (base_len + name_len + 2u >= FS_PATH_CAP) {
                continue;
            }

            for (j = 0u; j < base_len; ++j) {
                child[j] = full_path[j];
            }
            if (base_len == 0u || child[base_len - 1u] != '/') {
                child[base_len++] = '/';
            }
            for (j = 0u; j < name_len; ++j) {
                child[base_len + j] = entries[i].name[j];
            }
            child[base_len + name_len] = '\0';

            if (fs_raw_readlink(child, link_target, FS_PATH_CAP, &link_size) == FS_OK) {
                entries[i].type = FS_NODE_SYMLINK;
            }
        }
    }
    if (rc == FS_OK && full_path[0] == '/' && full_path[1] == '\0')
        return pseudo_fs_append_root(entries, cap, out_count);
    return rc;
}

int fs_core_read_file(const char* path, char* buffer, uint32_t cap, uint32_t* out_size) {
    char full_path[FS_PATH_CAP];
    int rc;

    if (path == 0 || buffer == 0 || out_size == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (!perm_walk(full_path,0u,0)) return FS_ERR_ACCESS;
    if (pseudo_fs_is_path(full_path))
        return pseudo_fs_read_file(full_path, buffer, cap, out_size);
    if (g_root_driver == 0 || g_vfs_driver->read_file == 0) {
        return FS_ERR_INVALID;
    }

    {
        char resolved[FS_PATH_CAP];
        rc = fs_resolve_final_symlink(full_path, resolved, FS_PATH_CAP);
        if (rc != FS_OK) {
            return rc;
        }
        if (!fs_user_allowed(resolved,0,0)) return FS_ERR_ACCESS;
        return g_vfs_driver->read_file(resolved, buffer, cap, out_size);
    }
}

int fs_core_open(const char* path, uint32_t flags, uint32_t* out_node_id) {
    char full_path[FS_PATH_CAP];
    int rc;
    uint32_t bits = ((flags & FS_O_RDONLY)?4u:0u)|((flags & FS_O_WRONLY)?2u:0u);

    if (path == 0 || out_node_id == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (pseudo_fs_is_path(full_path)) {
        if(!perm_walk(full_path,bits,0))return FS_ERR_ACCESS;
        return pseudo_fs_open(full_path,flags,out_node_id);
    }
    if (g_root_driver == 0 || g_vfs_driver->open == 0) {
        return FS_ERR_INVALID;
    }

    {
        char resolved[FS_PATH_CAP];

        fs_stat_t st;
        rc=raw_stat(full_path,&st);
        if(rc==FS_ERR_NOT_FOUND && (flags&FS_O_CREAT)){
            if(!perm_walk(full_path,3u,1))return FS_ERR_ACCESS;
            rc=g_vfs_driver->open(full_path,flags,out_node_id);
            if(rc==FS_OK){
                rc=perm_new(full_path,0644u);
                if(rc!=FS_OK){(void)g_vfs_driver->close(*out_node_id);if(g_vfs_driver->unlink)(void)g_vfs_driver->unlink(full_path);}
            }
            return rc;
        }
        if(rc!=FS_OK)return rc;
        if(!perm_walk(full_path,0u,0))return FS_ERR_ACCESS;

        rc = fs_resolve_final_symlink(full_path, resolved, FS_PATH_CAP);
        if (rc != FS_OK) {
            return rc;
        }
        if (!perm_walk(resolved,bits,0)) return FS_ERR_ACCESS;
        return g_vfs_driver->open(resolved, flags, out_node_id);
    }
}

int fs_core_read(uint32_t node_id, uint32_t offset, char* buffer, uint32_t cap, uint32_t* out_size) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_read(node_id, offset, buffer, cap, out_size);
    if (g_root_driver == 0 || g_vfs_driver->read == 0) {
        return FS_ERR_INVALID;
    }

    return g_vfs_driver->read(node_id, offset, buffer, cap, out_size);
}

int fs_core_write(uint32_t node_id, uint32_t offset, const char* buffer, uint32_t size, uint32_t* out_written) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_write(node_id, offset, buffer, size, out_written);
    if (g_root_driver == 0 || g_vfs_driver->write == 0) {
        return FS_ERR_READ_ONLY;
    }

    return g_vfs_driver->write(node_id, offset, buffer, size, out_written);
}

int fs_core_size(uint32_t node_id, uint32_t* out_size) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_size(node_id, out_size);
    if (g_root_driver == 0 || g_vfs_driver->size == 0) {
        return FS_ERR_INVALID;
    }

    return g_vfs_driver->size(node_id, out_size);
}

int fs_core_close(uint32_t node_id) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_close(node_id);
    if (g_root_driver == 0 || g_vfs_driver->close == 0) {
        return FS_OK;
    }

    return g_vfs_driver->close(node_id);
}

int fs_core_stat(const char* path, fs_stat_t* out_stat) {
    char full_path[FS_PATH_CAP];
    int rc;

    if (path == 0 || out_stat == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (!perm_walk(full_path,0u,0)) return FS_ERR_ACCESS;
    if (pseudo_fs_is_path(full_path)) return pseudo_fs_stat(full_path, out_stat);
    if (g_root_driver == 0 || g_vfs_driver->stat == 0) {
        return FS_ERR_INVALID;
    }

    {
        char resolved[FS_PATH_CAP];
        rc = fs_resolve_final_symlink(full_path, resolved, FS_PATH_CAP);
        if (rc != FS_OK) {
            return rc;
        }
        if(!perm_walk(resolved,0u,0))return FS_ERR_ACCESS;
        rc=g_vfs_driver->stat(resolved,out_stat);
        if(rc==FS_OK){system1_file_perm_t v;perm_value(resolved,out_stat->mode,&v);out_stat->mode|=v.mode;}
        return rc;
    }
}

int fs_core_fstat(uint32_t node_id, fs_stat_t* out_stat) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_fstat(node_id, out_stat);
    if (g_root_driver == 0 || g_vfs_driver->fstat == 0) {
        return FS_ERR_INVALID;
    }

    return g_vfs_driver->fstat(node_id, out_stat);
}

int fs_core_pin_exec(uint32_t node_id) {
    if (PSEUDO_IS_FD(node_id)) return FS_ERR_INVALID;
    return mount_core_pin_exec(node_id);
}

void fs_core_unpin_exec(uint32_t node_id) {
    if (!PSEUDO_IS_FD(node_id)) mount_core_unpin_exec(node_id);
}

int fs_core_unlink(const char* path) {
    char full_path[FS_PATH_CAP];
    int rc;

    if (path == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }
    if (!perm_walk(full_path,3u,1)) return FS_ERR_ACCESS;

    if (pseudo_fs_is_path(full_path)) return FS_ERR_READ_ONLY;
    if (g_root_driver == 0 || g_vfs_driver->unlink == 0) {
        return FS_ERR_READ_ONLY;
    }

    rc=g_vfs_driver->unlink(full_path);
    return rc==FS_OK?perm_remove(full_path):rc;
}

int fs_core_rmdir(const char* path) {
    char full_path[FS_PATH_CAP];
    int rc;
    if (!path || !g_root_driver || !g_vfs_driver->rmdir) return FS_ERR_READ_ONLY;
    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) return rc;
    if (!perm_walk(full_path,3u,1)) return FS_ERR_ACCESS;
    if (full_path[0] == '/' && full_path[1] == '\0') return FS_ERR_INVALID;
    if (pseudo_fs_is_path(full_path)) return FS_ERR_READ_ONLY;
    rc=g_vfs_driver->rmdir(full_path);
    return rc==FS_OK?perm_remove(full_path):rc;
}

int fs_core_readlink(const char* path, char* buffer, uint32_t cap, uint32_t* out_size) {
    char full_path[FS_PATH_CAP];
    int rc;

    if (path == 0 || buffer == 0 || out_size == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (!fs_user_allowed(full_path,0,0)) return FS_ERR_ACCESS;
    return fs_raw_readlink(full_path, buffer, cap, out_size);
}

int fs_core_symlink(const char* target, const char* linkpath) {
    char full_path[FS_PATH_CAP];
    char data[FS_PATH_CAP + 16u];
    uint32_t target_len = 0u;
    uint32_t i;
    uint32_t node_id = 0u;
    uint32_t written = 0u;
    int rc;

    if (target == 0 || target[0] == '\0' || linkpath == 0 || linkpath[0] == '\0') {
        return FS_ERR_INVALID;
    }

    while (target[target_len] != '\0') {
        if (target_len + FS_SYMLINK_PREFIX_LEN + 1u >= (uint32_t)sizeof(data)) {
            return FS_ERR_NO_SPACE;
        }
        ++target_len;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), linkpath, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }
    if (!perm_walk(full_path,3u,1)) return FS_ERR_ACCESS;
    if (g_root_driver == 0 || g_vfs_driver->open == 0 || g_vfs_driver->write == 0) {
        return FS_ERR_READ_ONLY;
    }

    { fs_stat_t st; if(raw_stat(full_path,&st)==FS_OK)return FS_ERR_EXISTS; }
    for (i = 0u; i < FS_SYMLINK_PREFIX_LEN; ++i) {
        data[i] = FS_SYMLINK_PREFIX[i];
    }
    for (i = 0u; i < target_len; ++i) {
        data[FS_SYMLINK_PREFIX_LEN + i] = target[i];
    }

    rc = g_vfs_driver->open(full_path, FS_O_CREAT | FS_O_TRUNC | FS_O_WRONLY, &node_id);
    if (rc != FS_OK) {
        return rc;
    }

    rc = g_vfs_driver->write(node_id, 0u, data,
                              FS_SYMLINK_PREFIX_LEN + target_len, &written);
    (void)g_vfs_driver->close(node_id);
    if (rc != FS_OK) {
        return rc;
    }
    if(written!=FS_SYMLINK_PREFIX_LEN+target_len)return FS_ERR_INVALID;
    rc=perm_new(full_path,0777u);
    if(rc!=FS_OK&&g_vfs_driver->unlink)(void)g_vfs_driver->unlink(full_path);
    return rc;
}

void fs_core_get_stats(fs_core_stats_t* out_stats) {
    if (out_stats == 0) {
        return;
    }

    ramfs_core_get_stats(&out_stats->ramfs);
    out_stats->dirty_dir_count = 0u;
    out_stats->dirty_file_count = 0u;
    out_stats->boot_media_kind = (uint32_t)g_media_kind;
    out_stats->boot_media_buffer_bytes = 0u;
    out_stats->block_cache_bytes = 0u;
    out_stats->largest_fs_scratch_bytes = 0u;

    if (g_media_kind == FS_MEDIA_FAT12) {
        out_stats->block_cache_bytes = fat12_core_buffer_bytes();
        out_stats->largest_fs_scratch_bytes = fat12_core_buffer_bytes();
    }
}


uint8_t fs_core_is_writable(void) {
    if (g_root_driver == 0) return 0u;
    if (g_media_kind == FS_MEDIA_ISO9660) return 0u;
    return 1u;
}

const char* fs_core_root_type(void) {
    if (g_media_kind == FS_MEDIA_FAT12) return "fat12";
    if (g_media_kind == FS_MEDIA_ISO9660) return "iso9660";
    return "ramfs";
}
