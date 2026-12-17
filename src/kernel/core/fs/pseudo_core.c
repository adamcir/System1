#include "pseudo_fs.h"
#include "devfs.h"
#include "procfs.h"

/* Virtual mount points independent of FAT12/ISO9660/RAMFS.
 * File IDs have the top bit set and never alias physical filesystem IDs.
 */
#define PROC_ID_BASE 0x100u
#define PROC_COUNT 7u
static const char* const proc_names[] = {"version", "uptime", "meminfo", "modules", "swaps", "partitions", "mounts"};
static const char dev_dir[] = "dev", proc_dir[] = "proc";

static int same(const char* a, const char* b) {
    if (!a || !b) return 0;
    while (*a && *b && *a == *b) { ++a; ++b; }
    return *a == 0 && *b == 0;
}
static int mount(const char* p) {
    if (!p || p[0] != '/') return 0;
    if (p[1] == 'd' && p[2] == 'e' && p[3] == 'v' &&
        (p[4] == 0 || p[4] == '/')) return 1;
    if (p[1] == 'p' && p[2] == 'r' && p[3] == 'o' && p[4] == 'c' &&
        (p[5] == 0 || p[5] == '/')) return 2;
    return 0;
}
int pseudo_fs_is_path(const char* path) { return mount(path) != 0; }
static int lookup(const char* path) {
    uint32_t i;
    int kind = mount(path);
    if (kind == 1) {
        if (same(path, "/dev")) return -2;
        return devfs_lookup(path + 5u);
    } else if (kind == 2) {
        if (same(path, "/proc")) return -3;
        for (i = 0u; i < PROC_COUNT; ++i) {
            const char* prefix = path + 6u;
            if (same(prefix, proc_names[i])) return (int)(i + PROC_ID_BASE);
        }
    }
    return -1;
}
int pseudo_fs_change_dir(const char* path) {
    int n = lookup(path);
    if (n == -2 || n == -3) return FS_OK;
    return n == -1 ? FS_ERR_NOT_FOUND : FS_ERR_NOT_DIR;
}
int pseudo_fs_list_dir(const char* path, fs_dirent_t* entries, uint32_t cap, uint32_t* count) {
    int id = lookup(path);
    uint32_t i, total;
    if (!entries || !count) return FS_ERR_INVALID;
    if (id != -2 && id != -3) return id < 0 ? FS_ERR_NOT_FOUND : FS_ERR_NOT_DIR;
    total = id == -2 ? devfs_count() : PROC_COUNT;
    if (cap < total + 2u) return FS_ERR_NO_SPACE;
    entries[0].name = "."; entries[0].type = FS_NODE_DIR;
    entries[1].name = ".."; entries[1].type = FS_NODE_DIR;
    for (i = 0u; i < total; ++i) {
        entries[i + 2u].name = id == -2 ? devfs_name(i) : proc_names[i];
        entries[i + 2u].type = FS_NODE_FILE;
    }
    *count = total + 2u;
    return FS_OK;
}
int pseudo_fs_append_root(fs_dirent_t* entries, uint32_t cap, uint32_t* count) {
    uint32_t i;
    int has_dev = 0, has_proc = 0;
    if (!entries || !count || *count > cap) return FS_ERR_INVALID;
    for (i = 0u; i < *count; ++i) {
        if (same(entries[i].name, "dev")) has_dev = 1;
        if (same(entries[i].name, "proc")) has_proc = 1;
    }
    if (*count + (uint32_t)(!has_dev) + (uint32_t)(!has_proc) > cap) return FS_ERR_NO_SPACE;
    if (!has_dev) { entries[*count].name = dev_dir; entries[*count].type = FS_NODE_DIR; ++*count; }
    if (!has_proc) { entries[*count].name = proc_dir; entries[*count].type = FS_NODE_DIR; ++*count; }
    return FS_OK;
}
static int stat_id(int id, fs_stat_t* st) {
    if (!st) return FS_ERR_INVALID;
    if (id == -2 || id == -3) { st->mode = FS_MODE_DIR; st->size = 0u; return FS_OK; }
    if (id < 0) return FS_ERR_NOT_FOUND;
    if ((uint32_t)id < PROC_ID_BASE) return devfs_stat((uint32_t)id, st);
    if ((uint32_t)id >= PROC_ID_BASE + PROC_COUNT) return FS_ERR_NOT_FOUND;
    st->mode = FS_MODE_FILE;
    st->size = 0u;
    return procfs_size((uint32_t)id - PROC_ID_BASE, &st->size);
}
int pseudo_fs_stat(const char* path, fs_stat_t* st) { return stat_id(lookup(path), st); }
int pseudo_fs_open(const char* path, uint32_t flags, uint32_t* out) {
    int id = lookup(path);
    if (!out) return FS_ERR_INVALID;
    if (id == -2 || id == -3) return FS_ERR_IS_DIR;
    if (id < 0) return FS_ERR_NOT_FOUND;
    /* Device nodes already exist. O_CREAT/O_TRUNC do not allocate or
     * truncate a character device; this is needed by SMU 'write'.
     * /proc remains strictly read-only.
     */
    if ((uint32_t)id < PROC_ID_BASE) {
        int rc = devfs_open((uint32_t)id, flags);
        if (rc != FS_OK) return rc;
    } else if (flags & (FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC)) return FS_ERR_READ_ONLY;
    *out = PSEUDO_FD_TAG | (uint32_t)id;
    return FS_OK;
}
int pseudo_fs_read(uint32_t id, uint32_t offset, char* b, uint32_t cap, uint32_t* n) {
    id &= ~PSEUDO_FD_TAG;
    return id < PROC_ID_BASE ? devfs_read(id, offset, b, cap, n) :
           id < PROC_ID_BASE + PROC_COUNT ? procfs_read(id - PROC_ID_BASE, offset, b, cap, n) : FS_ERR_INVALID;
}
int pseudo_fs_write(uint32_t id, uint32_t offset, const char* b, uint32_t len, uint32_t* n) {
    id &= ~PSEUDO_FD_TAG;
    return id < PROC_ID_BASE ? devfs_write(id, offset, b, len, n) : FS_ERR_READ_ONLY;
}
int pseudo_fs_size(uint32_t id, uint32_t* size) {
    id &= ~PSEUDO_FD_TAG;
    if (!size) return FS_ERR_INVALID;
    if (id < PROC_ID_BASE) return devfs_size(id, size);
    if (id >= PROC_ID_BASE + PROC_COUNT) return FS_ERR_INVALID;
    return procfs_size(id - PROC_ID_BASE, size);
}
int pseudo_fs_fstat(uint32_t id, fs_stat_t* st) { return stat_id((int)(id & ~PSEUDO_FD_TAG), st); }
int pseudo_fs_close(uint32_t id) {
    id &= ~PSEUDO_FD_TAG;
    return (id < devfs_count() || (id >= PROC_ID_BASE && id < PROC_ID_BASE + PROC_COUNT)) ? FS_OK : FS_ERR_INVALID;
}
int pseudo_fs_read_file(const char* path, char* b, uint32_t cap, uint32_t* size) {
    uint32_t id;
    int rc = pseudo_fs_open(path, FS_O_RDONLY, &id);
    if (rc != FS_OK) return rc;
    return pseudo_fs_read(id, 0u, b, cap, size);
}
