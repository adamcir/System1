/* Secondary FAT volume mutations. The legacy floppy writer remains separate.
 * File replacement keeps the old chain live until the new data and directory
 * entry are committed. No cluster is freed after an ambiguous metadata write.
 */
#define FAT_UNKNOWN 0xffffffffu
#define FAT_ATTR_READ_ONLY 0x01u
#define FAT_ATTR_ARCHIVE 0x20u

static void fat_put32(uint8_t* p, uint32_t value) {
    for (unsigned i = 0; i < 4u; ++i) p[i] = (uint8_t)(value >> (8u * i));
}

static int fat_fsinfo_valid(const uint8_t* p) {
    return fat12_le32(p) == 0x41615252u && fat12_le32(p + 484u) == 0x61417272u &&
           fat12_le32(p + 508u) == 0xaa550000u;
}

static int fat_write_fsinfo(uint32_t sector, uint32_t free_count) {
    if (!sector) return FS_OK;
    int rc = block_core_read(volume->dev, sector, 1u, g_fat12_work_sector);
    if (rc != FS_OK) return rc;
    if (!fat_fsinfo_valid(g_fat12_work_sector)) return FS_OK;
    fat_put32(g_fat12_work_sector + 488u, free_count);
    fat_put32(g_fat12_work_sector + 492u, FAT_UNKNOWN);
    return block_core_write(volume->dev, sector, 1u, g_fat12_work_sector);
}

int fat12_core_enable_write(fat12_volume_t* selected) {
    if (!selected || !selected->dev->write) return FS_ERR_READ_ONLY;
    if (!selected->root_cluster && selected->bpb.root_entry_count % 16u) return FS_ERR_INVALID;
    if (selected->fsinfo_sector &&
        block_core_read(selected->dev, selected->fsinfo_sector, 1u, g_fat12_work_sector) == FS_OK &&
        fat_fsinfo_valid(g_fat12_work_sector)) {
        uint32_t free_count = fat12_le32(g_fat12_work_sector + 488u);
        uint32_t hint = fat12_le32(g_fat12_work_sector + 492u);
        if (free_count <= selected->cluster_count) selected->free_clusters = free_count;
        if (hint >= 2u && hint < selected->reserved_cluster && hint - 2u < selected->cluster_count)
            selected->next_free = hint;
    }
    selected->secondary_rw = 1u;
    return FS_OK;
}

int fat12_core_volume_writable(const fat12_volume_t* selected) {
    return selected && selected->secondary_rw && !selected->write_failed;
}

int fat12_core_flush_volume(fat12_volume_t* selected) {
    int rc = FS_OK;
    if (!selected || !selected->fsinfo_dirty) return FS_OK;
    fat12_core_select_volume(selected);
    uint32_t count = volume->write_failed ? FAT_UNKNOWN : volume->free_clusters;
    rc = fat_write_fsinfo(volume->fsinfo_sector, count);
    if (rc == FS_OK) rc = fat_write_fsinfo(volume->backup_fsinfo, count);
    if (rc == FS_OK) volume->fsinfo_dirty = 0u;
    fat12_core_select_volume(0);
    return rc;
}

static int fat_rw_sector_write(uint32_t lba, const void* buffer) {
    int rc = block_core_write(volume->dev, lba, 1u, buffer);
    if (rc != FS_OK) volume->write_failed = 1u;
    return rc;
}

static int fat_rw_prepare(void) {
    int rc;
    if (!fat12_core_volume_writable(volume)) return FS_ERR_READ_ONLY;
    if (volume->fsinfo_dirty || !volume->fsinfo_sector) return FS_OK;
    rc = fat_write_fsinfo(volume->fsinfo_sector, FAT_UNKNOWN);
    if (rc == FS_OK) rc = fat_write_fsinfo(volume->backup_fsinfo, FAT_UNKNOWN);
    if (rc != FS_OK) { volume->write_failed = 1u; return rc; }
    volume->fsinfo_dirty = 1u;
    return FS_OK;
}

/* Update the selected FAT or every mirrored copy, preserving adjacent packed
 * FAT12 entries and FAT32's reserved upper nibble. */
static int fat_rw_set(uint32_t cluster, uint32_t value) {
    if (!fat12_valid_cluster(cluster)) return FS_ERR_INVALID;
    int rc = fat_rw_prepare();
    if (rc != FS_OK) return rc;
    uint32_t offset = volume->fat_bits == 12u ? cluster + cluster / 2u :
                      volume->fat_bits == 16u ? cluster * 2u : cluster * 4u;
    uint32_t copies = volume->fat_mirrored ? volume->bpb.fat_count : 1u;
    for (uint32_t i = 0; i < copies; ++i) {
        uint32_t sector = volume->first_fat_lba + i * volume->bpb.sectors_per_fat + offset / 512u;
        uint32_t pos = offset % 512u;
        uint8_t* p = g_fat12_work_sector;
        rc = block_core_read(volume->dev, sector, 1u, p);
        if (rc != FS_OK) { volume->write_failed = 1u; return rc; }
        if (volume->fat_bits == 12u) {
            uint16_t old;
            if (pos == 511u) {
                uint8_t second[512];
                rc = block_core_read(volume->dev, sector + 1u, 1u, second);
                if (rc != FS_OK) { volume->write_failed = 1u; return rc; }
                old = (uint16_t)p[pos] | (uint16_t)second[0] << 8;
                uint16_t entry = cluster & 1u ? (old & 0x000fu) | (value << 4) :
                                                (old & 0xf000u) | (value & 0xfffu);
                p[pos] = (uint8_t)entry;
                second[0] = (uint8_t)(entry >> 8);
                rc = fat_rw_sector_write(sector, p);
                if (rc == FS_OK) rc = fat_rw_sector_write(sector + 1u, second);
                if (rc != FS_OK) return rc;
                continue;
            }
            old = fat12_le16(p + pos);
            uint16_t entry = cluster & 1u ? (old & 0x000fu) | (value << 4) :
                                            (old & 0xf000u) | (value & 0xfffu);
            fat12_put_le16(p + pos, entry);
        } else if (volume->fat_bits == 16u) fat12_put_le16(p + pos, (uint16_t)value);
        else fat_put32(p + pos, (fat12_le32(p + pos) & 0xf0000000u) | (value & 0x0fffffffu));
        rc = fat_rw_sector_write(sector, p);
        if (rc != FS_OK) return rc;
    }
    return FS_OK;
}

static int fat_rw_free(uint32_t cluster) {
    if (!cluster) return FS_OK;
    /* Validate before freeing anything; malformed cycles must not free a
     * cluster twice. */
    uint32_t next = cluster, count = 0;
    fat_chain_walk_t walk = {cluster, 1u, 0u};
    while (next != FAT_CHAIN_END) {
        if (!fat12_valid_cluster(next) || ++count > volume->cluster_count) return FS_ERR_INVALID;
        next = fat_chain_advance(&walk, next);
    }
    while (cluster != FAT_CHAIN_END) {
        next = fat12_get_next_cluster(cluster);
        if (!next) return FS_ERR_INVALID;
        int rc = fat_rw_set(cluster, 0u);
        if (rc != FS_OK) return rc;
        if (volume->free_clusters < volume->cluster_count) ++volume->free_clusters;
        else volume->free_clusters = FAT_UNKNOWN;
        if (cluster < volume->next_free) volume->next_free = cluster;
        cluster = next;
    }
    return FS_OK;
}

static int fat_rw_alloc(uint32_t* out) {
    uint32_t cluster = volume->next_free;
    for (uint32_t i = 0; i < volume->cluster_count; ++i) {
        if (!fat12_valid_cluster(cluster)) cluster = 2u;
        uint32_t value;
        int rc = fat_read_entry(cluster, &value);
        if (rc != FS_OK) return rc;
        if (!value) {
            rc = fat_rw_set(cluster, volume->reserved_cluster + 15u);
            if (rc != FS_OK) return rc;
            if (volume->free_clusters != FAT_UNKNOWN && volume->free_clusters) --volume->free_clusters;
            else volume->free_clusters = FAT_UNKNOWN;
            volume->next_free = cluster + 1u;
            *out = cluster;
            return FS_OK;
        }
        ++cluster;
    }
    return FS_ERR_NO_SPACE;
}

static int fat_rw_zero_cluster(uint32_t cluster) {
    for (unsigned i = 0; i < 512u; ++i) g_fat12_work_sector[i] = 0u;
    uint32_t lba = fat12_cluster_to_lba(cluster);
    for (unsigned i = 0; i < volume->bpb.sectors_per_cluster; ++i) {
        int rc = fat_rw_sector_write(lba + i, g_fat12_work_sector);
        if (rc != FS_OK) return rc;
    }
    return FS_OK;
}

static int fat_rw_alloc_chain(uint32_t count, uint32_t* out) {
    uint32_t first = 0u, last = 0u;
    while (count--) {
        uint32_t cluster;
        int rc = fat_rw_alloc(&cluster);
        if (rc != FS_OK) {
            if (!volume->write_failed && fat_rw_free(first) != FS_OK) volume->write_failed = 1u;
            return rc;
        }
        if (last) {
            rc = fat_rw_set(last, cluster);
            if (rc != FS_OK) return rc;
        } else first = cluster;
        last = cluster;
    }
    *out = first;
    return FS_OK;
}

typedef struct {
    uint32_t cluster, sector;
    fat_chain_walk_t walk;
} fat_dir_cursor_t;

static fat_dir_cursor_t fat_dir_cursor(uint32_t cluster) {
    return (fat_dir_cursor_t){cluster, 0u, {cluster, 1u, 0u}};
}

static uint32_t fat_dir_lba(const fat_dir_cursor_t* cursor) {
    return fat12_cluster_to_lba(cursor->cluster) + cursor->sector;
}

static int fat_dir_next(fat_dir_cursor_t* cursor) {
    ++cursor->sector;
    if (!cursor->cluster)
        return cursor->sector < volume->bpb.root_dir_sectors ? FS_OK : FS_ERR_NOT_FOUND;
    if (cursor->sector < volume->bpb.sectors_per_cluster) return FS_OK;
    uint32_t next = fat_chain_advance(&cursor->walk, cursor->cluster);
    if (next == FAT_CHAIN_END) return FS_ERR_NOT_FOUND;
    if (!fat12_valid_cluster(next)) return FS_ERR_INVALID;
    cursor->cluster = next;
    cursor->sector = 0u;
    return FS_OK;
}

typedef struct {
    fat12_entry_ref_t ref;
    uint32_t cluster, size;
    uint8_t attr, long_name;
} fat_rw_entry_t;

/* Scan using display and actual short names. Existing long-name files stay
 * readable; mutations use 8.3 entries only so LFN records are never orphaned. */
static int fat_rw_lookup(uint32_t dir, const char* name, fat_rw_entry_t* out) {
    fat_dir_cursor_t cursor = fat_dir_cursor(dir);
    char lfn[FS_NAME_CAP] = {0}, display[FS_NAME_CAP], short_name[FS_NAME_CAP];
    uint8_t valid = 0u, has_lfn = 0u;
    int rc;
    do {
        uint32_t lba = fat_dir_lba(&cursor);
        rc = block_core_read(volume->dev, lba, 1u, g_fat12_work_sector);
        if (rc != FS_OK) return rc;
        for (unsigned i = 0; i < 16u; ++i) {
            const uint8_t* e = g_fat12_work_sector + i * 32u;
            if (e[0] == FAT12_ENTRY_FREE) return FS_ERR_NOT_FOUND;
            if (e[0] == FAT12_ENTRY_DELETED) { fat12_lfn_clear(lfn, &valid); has_lfn = 0; continue; }
            if (e[11] == FAT12_ATTR_LONG_NAME) { fat12_lfn_read_entry(lfn, &valid, e); has_lfn = 1; continue; }
            if (!(e[11] & FAT12_ATTR_VOLUME_ID)) {
                fat12_copy_display_name(display, e, lfn, valid);
                fat12_copy_83_name(short_name, e);
                if (fat12_name_eq(name, display) || fat12_name_eq(name, short_name)) {
                    *out = (fat_rw_entry_t){{lba, i * 32u}, fat_entry_cluster(e), fat12_le32(e + 28u), e[11], has_lfn};
                    return FS_OK;
                }
            }
            fat12_lfn_clear(lfn, &valid);
            has_lfn = 0;
        }
        rc = fat_dir_next(&cursor);
    } while (rc == FS_OK);
    return rc;
}

static int fat_rw_parent(const char* path, uint32_t* dir, char leaf[FS_NAME_CAP]) {
    char parent[FS_PATH_CAP];
    uint8_t is_dir;
    int rc = fat12_split_create_path(path, parent, leaf);
    if (rc != FS_OK) return rc;
    rc = fat12_resolve_path(parent, dir, &is_dir);
    if (rc != FS_OK) return rc;
    return is_dir ? FS_OK : FS_ERR_NOT_DIR;
}

static int fat_rw_name(const char* name, uint8_t out[11]) {
    for (unsigned i = 0; name[i]; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c <= 32u || c >= 127u || c == '"' || c == '*' || c == '+' || c == ',' ||
            c == ':' || c == ';' || c == '<' || c == '=' || c == '>' || c == '?' ||
            c == '[' || c == '\\' || c == ']' || c == '|') return FS_ERR_INVALID;
    }
    return fat12_make_83_file_name(name, out);
}

static int fat_rw_slot(uint32_t dir, fat12_entry_ref_t* ref) {
    fat_dir_cursor_t cursor = fat_dir_cursor(dir);
    int rc;
    int previous_lfn = 0;
    do {
        uint32_t lba = fat_dir_lba(&cursor);
        rc = block_core_read(volume->dev, lba, 1u, g_fat12_work_sector);
        if (rc != FS_OK) return rc;
        for (unsigned i = 0; i < 16u; ++i) {
            uint8_t first = g_fat12_work_sector[i * 32u];
            if (first != FAT12_ENTRY_FREE && first != FAT12_ENTRY_DELETED) {
                previous_lfn = g_fat12_work_sector[i * 32u + 11u] == FAT12_ATTR_LONG_NAME;
                continue;
            }
            if (previous_lfn) {
                if (first == FAT12_ENTRY_FREE) return FS_ERR_INVALID;
                previous_lfn = 0;
                continue;
            }
            *ref = (fat12_entry_ref_t){lba, i * 32u};
            /* Preserve a terminator after consuming an end marker. */
            if (first == FAT12_ENTRY_FREE) {
                if (i < 15u) {
                    if (g_fat12_work_sector[(i + 1u) * 32u]) {
                        g_fat12_work_sector[(i + 1u) * 32u] = 0u;
                        return fat_rw_sector_write(lba, g_fat12_work_sector);
                    }
                } else {
                    rc = fat_dir_next(&cursor);
                    if (rc == FS_ERR_NOT_FOUND) return FS_OK;
                    if (rc != FS_OK) return rc;
                    lba = fat_dir_lba(&cursor);
                    rc = block_core_read(volume->dev, lba, 1u, g_fat12_work_sector);
                    if (rc != FS_OK) return rc;
                    if (g_fat12_work_sector[0]) {
                        g_fat12_work_sector[0] = 0u;
                        return fat_rw_sector_write(lba, g_fat12_work_sector);
                    }
                }
            }
            return FS_OK;
        }
        rc = fat_dir_next(&cursor);
    } while (rc == FS_OK);
    if (rc != FS_ERR_NOT_FOUND) return rc;
    if (!cursor.cluster) return FS_ERR_NO_SPACE; /* Fixed FAT12/16 root. */
    uint32_t new_cluster;
    rc = fat_rw_alloc(&new_cluster);
    if (rc != FS_OK) return rc;
    rc = fat_rw_zero_cluster(new_cluster);
    if (rc != FS_OK) return rc;
    rc = fat_rw_set(cursor.cluster, new_cluster);
    if (rc != FS_OK) return rc;
    *ref = (fat12_entry_ref_t){fat12_cluster_to_lba(new_cluster), 0u};
    return FS_OK;
}

static void fat_rw_set_entry_data(uint8_t* e, uint32_t cluster, uint32_t size) {
    fat12_put_le16(e + 20u, volume->fat_bits == 32u ? (uint16_t)(cluster >> 16) : 0u);
    fat12_put_le16(e + 26u, (uint16_t)cluster);
    fat_put32(e + 28u, size);
}

static int fat_rw_new_entry(fat12_entry_ref_t ref, const uint8_t name[11], uint8_t attr, uint32_t cluster) {
    int rc = block_core_read(volume->dev, ref.lba, 1u, g_fat12_work_sector);
    if (rc != FS_OK) return rc;
    uint8_t* e = g_fat12_work_sector + ref.offset;
    fat12_image_write_dir_entry(e, name, attr, (uint16_t)cluster, 0u);
    fat_rw_set_entry_data(e, cluster, 0u);
    fat12_put_le16(e + 16u, 0x21u); /* 1980-01-01. */
    fat12_put_le16(e + 18u, 0x21u);
    fat12_put_le16(e + 24u, 0x21u);
    return fat_rw_sector_write(ref.lba, g_fat12_work_sector);
}

static int fat_rw_publish(fat12_entry_ref_t ref, uint32_t cluster, uint32_t size) {
    int rc = block_core_read(volume->dev, ref.lba, 1u, g_fat12_work_sector);
    if (rc != FS_OK) return rc;
    uint8_t* e = g_fat12_work_sector + ref.offset;
    fat_rw_set_entry_data(e, cluster, size);
    e[11] |= FAT_ATTR_ARCHIVE;
    return fat_rw_sector_write(ref.lba, g_fat12_work_sector);
}

static int fat_rw_open_conflict(fat12_entry_ref_t ref, int writing) {
    for (unsigned i = 0; i < FAT12_OPEN_FILE_CAP; ++i) {
        fat12_open_file_t* f = &volume->open_files[i];
        if (f->used && f->entry_lba == ref.lba && f->entry_offset == ref.offset &&
            (writing || (f->flags & FS_O_WRONLY))) return 1;
    }
    return 0;
}

static int fat_rw_open(const char* path, uint32_t flags, uint32_t* node) {
    char leaf[FS_NAME_CAP];
    uint32_t dir;
    fat_rw_entry_t entry;
    int writing = (flags & (FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC | FS_O_APPEND)) != 0u;
    int rc;
    unsigned slot;
    if (fat12_streq(path, "/")) return FS_ERR_IS_DIR;
    for (slot = 0u; slot < FAT12_OPEN_FILE_CAP && volume->open_files[slot].used; ++slot) {}
    if (slot == FAT12_OPEN_FILE_CAP) return FS_ERR_NO_SPACE;
    if (writing && !fat12_core_volume_writable(volume)) return FS_ERR_READ_ONLY;
    rc = fat_rw_parent(path, &dir, leaf);
    if (rc != FS_OK) return rc;
    rc = fat_rw_lookup(dir, leaf, &entry);
    if (rc == FS_ERR_NOT_FOUND && (flags & FS_O_CREAT)) {
        uint8_t name[11];
        if (!(flags & FS_O_WRONLY)) return FS_ERR_INVALID;
        rc = fat_rw_name(leaf, name);
        if (rc != FS_OK) return rc;
        rc = fat_rw_slot(dir, &entry.ref);
        if (rc != FS_OK) return rc;
        rc = fat_rw_new_entry(entry.ref, name, FAT_ATTR_ARCHIVE, 0u);
        if (rc != FS_OK) return rc;
        entry.cluster = entry.size = 0u;
        entry.attr = FAT_ATTR_ARCHIVE;
        entry.long_name = 0u;
    } else if (rc != FS_OK) return rc;
    if (entry.attr & FAT12_ATTR_DIRECTORY) return FS_ERR_IS_DIR;
    if (writing && (entry.long_name || (entry.attr & FAT_ATTR_READ_ONLY))) return FS_ERR_ACCESS;
    if (fat_rw_open_conflict(entry.ref, writing)) return FS_ERR_BUSY;
    if (!fat_file_size_valid(entry.size)) return FS_ERR_INVALID;
    if (flags & FS_O_TRUNC) {
        if (!(flags & FS_O_WRONLY)) return FS_ERR_INVALID;
        rc = fat_rw_publish(entry.ref, 0u, 0u);
        if (rc != FS_OK) return rc;
        rc = fat_rw_free(entry.cluster);
        if (rc != FS_OK) return rc;
        entry.cluster = entry.size = 0u;
    }
    fat12_open_file_t* file = &volume->open_files[slot];
    file->used = 1u; file->exec_pinned = 0u;
    file->cluster = entry.cluster; file->size = entry.size; file->flags = flags;
    file->read_cluster = entry.cluster; file->read_index = 0u;
    file->read_walk = (fat_chain_walk_t){entry.cluster, 1u, 0u};
    file->entry_lba = entry.ref.lba; file->entry_offset = entry.ref.offset;
    fat12_copy_string(file->path, FS_PATH_CAP, path);
    *node = slot + 1u;
    return FS_OK;
}

static int fat_rw_write(fat12_open_file_t* file, uint32_t offset, const char* buffer,
                        uint32_t size, uint32_t* written) {
    if (!(file->flags & FS_O_WRONLY) || !fat12_core_volume_writable(volume)) return FS_ERR_READ_ONLY;
    if (!size) { *written = 0u; return FS_OK; }
    if (size > 0xffffffffu - offset) return FS_ERR_NO_SPACE;
    uint32_t new_size = offset + size;
    if (new_size < file->size) new_size = file->size;
    if (!fat_file_size_valid(new_size)) return FS_ERR_NO_SPACE;
    uint32_t cluster_bytes = (uint32_t)volume->bpb.sectors_per_cluster * 512u;
    uint32_t new_first, pos = 0u;
    int rc = fat_rw_alloc_chain((new_size - 1u) / cluster_bytes + 1u, &new_first);
    if (rc != FS_OK) return rc;
    uint32_t old = file->cluster, cluster = new_first;
    fat_chain_walk_t old_walk = {old, 1u, 0u}, new_walk = {cluster, 1u, 0u};
    while (pos < new_size) {
        uint32_t index = (pos % cluster_bytes) / 512u;
        uint32_t chunk = new_size - pos < 512u ? new_size - pos : 512u;
        if (pos && !index) {
            cluster = fat_chain_advance(&new_walk, cluster);
            if (pos < file->size) old = fat_chain_advance(&old_walk, old);
        }
        if (!fat12_valid_cluster(cluster)) { rc = FS_ERR_INVALID; goto failed; }
        if (pos < file->size) {
            if (!fat12_valid_cluster(old)) { rc = FS_ERR_INVALID; goto failed; }
            rc = block_core_read(volume->dev, fat12_cluster_to_lba(old) + index, 1u, g_fat12_sector);
            if (rc != FS_OK) goto failed;
        }
        for (unsigned i = 0; i < 512u; ++i) {
            if (i >= chunk || pos + i >= file->size) g_fat12_sector[i] = 0u;
            if (i < chunk && pos + i >= offset && pos + i - offset < size)
                g_fat12_sector[i] = (uint8_t)buffer[pos + i - offset];
        }
        rc = fat_rw_sector_write(fat12_cluster_to_lba(cluster) + index, g_fat12_sector);
        if (rc != FS_OK) goto failed;
        pos += chunk;
    }
    rc = fat_rw_publish((fat12_entry_ref_t){file->entry_lba, file->entry_offset}, new_first, new_size);
    if (rc != FS_OK) goto failed;
    old = file->cluster;
    file->cluster = new_first; file->size = new_size;
    file->read_cluster = new_first; file->read_index = 0u;
    file->read_walk = (fat_chain_walk_t){new_first, 1u, 0u};
    *written = size;
    /* New data is committed. A failed cleanup can leak space, never free
     * clusters that are still referenced from the live entry. */
    if (fat_rw_free(old) != FS_OK) volume->write_failed = 1u;
    return FS_OK;
failed:
    if (!volume->write_failed && fat_rw_free(new_first) != FS_OK) volume->write_failed = 1u;
    return rc;
}

static int fat_rw_mkdir(const char* path) {
    char leaf[FS_NAME_CAP]; uint8_t name[11]; uint32_t dir, cluster;
    uint8_t dot[11] = {'.',' ',' ',' ',' ',' ',' ',' ',' ',' ',' '};
    uint8_t dotdot[11] = {'.','.',' ',' ',' ',' ',' ',' ',' ',' ',' '};
    fat_rw_entry_t entry; fat12_entry_ref_t ref;
    if (!fat12_core_volume_writable(volume)) return FS_ERR_READ_ONLY;
    int rc = fat_rw_parent(path, &dir, leaf);
    if (rc != FS_OK) return rc;
    rc = fat_rw_lookup(dir, leaf, &entry);
    if (rc == FS_OK) return FS_ERR_EXISTS;
    if (rc != FS_ERR_NOT_FOUND) return rc;
    rc = fat_rw_name(leaf, name);
    if (rc != FS_OK) return rc;
    rc = fat_rw_slot(dir, &ref);
    if (rc != FS_OK) return rc;
    rc = fat_rw_alloc(&cluster);
    if (rc != FS_OK) return rc;
    rc = fat_rw_zero_cluster(cluster);
    if (rc != FS_OK) return rc;
    fat12_entry_ref_t dot_ref = {fat12_cluster_to_lba(cluster), 0u};
    rc = fat_rw_new_entry(dot_ref, dot, FAT12_ATTR_DIRECTORY, cluster);
    if (rc == FS_OK) {
        dot_ref.offset = 32u;
        rc = fat_rw_new_entry(dot_ref, dotdot, FAT12_ATTR_DIRECTORY, dir == volume->root_cluster ? 0u : dir);
    }
    if (rc == FS_OK) rc = fat_rw_new_entry(ref, name, FAT12_ATTR_DIRECTORY, cluster);
    if (rc != FS_OK && !volume->write_failed && fat_rw_free(cluster) != FS_OK) volume->write_failed = 1u;
    return rc;
}

static int fat_rw_empty_dir(uint32_t cluster) {
    if (!fat12_valid_cluster(cluster)) return FS_ERR_INVALID;
    fat_dir_cursor_t cursor = fat_dir_cursor(cluster);
    int rc;
    do {
        rc = block_core_read(volume->dev, fat_dir_lba(&cursor), 1u, g_fat12_work_sector);
        if (rc != FS_OK) return rc;
        for (unsigned i = 0; i < 16u; ++i) {
            const uint8_t* e = g_fat12_work_sector + i * 32u;
            if (e[0] == FAT12_ENTRY_FREE) return FS_OK;
            if (e[0] == FAT12_ENTRY_DELETED) continue;
            if (e[0] == '.' && (e[1] == ' ' || (e[1] == '.' && e[2] == ' '))) continue;
            return FS_ERR_NOT_EMPTY;
        }
        rc = fat_dir_next(&cursor);
    } while (rc == FS_OK);
    return rc == FS_ERR_NOT_FOUND ? FS_OK : rc;
}

static int fat_rw_remove(const char* path, int directory) {
    char leaf[FS_NAME_CAP]; uint32_t dir; fat_rw_entry_t entry;
    if (!fat12_core_volume_writable(volume)) return FS_ERR_READ_ONLY;
    int rc = fat_rw_parent(path, &dir, leaf);
    if (rc != FS_OK) return rc;
    rc = fat_rw_lookup(dir, leaf, &entry);
    if (rc != FS_OK) return rc;
    if (entry.long_name || (entry.attr & FAT_ATTR_READ_ONLY)) return FS_ERR_ACCESS;
    if (fat_rw_open_conflict(entry.ref, 1)) return FS_ERR_BUSY;
    if (directory) {
        if (!(entry.attr & FAT12_ATTR_DIRECTORY)) return FS_ERR_NOT_DIR;
        if (entry.cluster == volume->root_cluster) return FS_ERR_BUSY;
        rc = fat_rw_empty_dir(entry.cluster);
        if (rc != FS_OK) return rc;
    } else if (entry.attr & FAT12_ATTR_DIRECTORY) return FS_ERR_IS_DIR;
    rc = block_core_read(volume->dev, entry.ref.lba, 1u, g_fat12_work_sector);
    if (rc != FS_OK) return rc;
    g_fat12_work_sector[entry.ref.offset] = FAT12_ENTRY_DELETED;
    rc = fat_rw_sector_write(entry.ref.lba, g_fat12_work_sector);
    if (rc != FS_OK) return rc;
    return fat_rw_free(entry.cluster);
}
