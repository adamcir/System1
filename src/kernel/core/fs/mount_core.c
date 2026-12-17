#include "mount_core.h"
#include "fat12_core.h"
#include "iso9660_core.h"
#include "ramfs_core.h"
#include "process_core.h"

/* Physical driver node IDs are small and pseudo files use bit 31. */
#define MOUNT_SHIFT 24u
#define NODE_MASK ((1u << MOUNT_SHIFT) - 1u)

typedef struct {
    char device[BLOCK_DEVICE_NAME_CAP];
    char path[FS_PATH_CAP];
    block_device_t* block;
    fat12_volume_t* volume;
    iso9660_volume_t* iso;
    unsigned open_count;
} mounted_volume_t;

static mounted_volume_t mounts[MOUNT_CAP];
static const vfs_driver_t* root;

static unsigned length(const char* s) {
    unsigned n = 0;
    while (s[n]) ++n;
    return n;
}

static int under(const char* path, const char* prefix) {
    while (*prefix && *path == *prefix) { ++path; ++prefix; }
    return !*prefix && (!*path || *path == '/');
}

static mounted_volume_t* find_path(const char* path) {
    for (unsigned i = 0; i < MOUNT_CAP; ++i)
        if (mounts[i].block && under(path, mounts[i].path)) return &mounts[i];
    return 0;
}

static int cwd_busy(const char* path) {
    for (unsigned i = 0; i < PROCESS_MAX; ++i) {
        process_t* p = process_core_at(i);
        if (p && p->state != PROCESS_STATE_UNUSED && p->state != PROCESS_STATE_ZOMBIE &&
            under(p->cwd, path)) return 1;
    }
    return 0;
}

void mount_core_set_root(const vfs_driver_t* driver) { root = driver; }

int mount_core_contains(const char* path) { return find_path(path) != 0; }
int mount_core_writable(const char* path) {
    mounted_volume_t* m = find_path(path);
    return m && fat12_core_volume_writable(m->volume);
}

int mount_core_add(const char* device, const char* path, int writable) {
    block_device_t* block = block_core_find_device(device);
    mounted_volume_t* spare = 0;
    fs_stat_t st;
    fat12_volume_t* volume = 0;
    iso9660_volume_t* iso = 0;
    int rc;
    /* Foreign volumes are mounted below /mnt. */
    int optical = device[0] == 'c' && device[1] == 'd' && device[2] == 'r';
    int floppy = device[0] == 'f' && device[1] == 'd';
    if (!root || !under(path, "/mnt") || !block ||
        (!optical && !floppy && !(device[0] == 'a' && device[1] == 't' && device[2] == 'a')))
        return FS_ERR_INVALID;
    if (floppy && device[2] == '0' && block_core_get_root_device() &&
        block_core_get_root_device()->write)
        return FS_ERR_BUSY;
    if (writable && !block_core_is_partition(block)) return FS_ERR_READ_ONLY;
    for (unsigned i = 0; i < MOUNT_CAP; ++i) {
        if (!mounts[i].block) { if (!spare) spare = &mounts[i]; continue; }
        if (mounts[i].block == block || under(path, mounts[i].path) ||
            under(mounts[i].path, path)) return FS_ERR_BUSY;
        if (block_core_same_disk(mounts[i].block, block) &&
            (!block_core_is_partition(mounts[i].block) || !block_core_is_partition(block)))
            return FS_ERR_BUSY;
    }
    if (!spare) return FS_ERR_NO_SPACE;
    rc = root->stat(path, &st);
    if (rc != FS_OK) return rc;
    if ((st.mode & 0170000u) != FS_MODE_DIR) return FS_ERR_NOT_DIR;
    if (cwd_busy(path)) return FS_ERR_BUSY;
    rc = optical ? iso9660_core_create_volume(block, &iso) : fat12_core_create_volume(block, &volume);
    if (rc != FS_OK) return rc;
    if (writable && (rc = fat12_core_enable_write(volume)) != FS_OK) {
        fat12_core_destroy_volume(volume); return rc;
    }
    unsigned device_len = length(device), path_len = length(path);
    for (unsigned i = 0; i <= device_len; ++i) spare->device[i] = device[i];
    for (unsigned i = 0; i <= path_len; ++i) spare->path[i] = path[i];
    spare->block = block;
    spare->open_count = 0;
    spare->volume = volume;
    spare->iso = iso;
    return FS_OK;
}

int mount_core_remove(const char* path) {
    mounted_volume_t* m = find_path(path);
    if (!m || length(path) != length(m->path)) return FS_ERR_NOT_FOUND;
    if (m->open_count || cwd_busy(path)) return FS_ERR_BUSY;
    int rc = m->volume ? fat12_core_flush_volume(m->volume) : FS_OK;
    if (rc != FS_OK) return rc;
    if (m->volume) fat12_core_destroy_volume(m->volume);
    if (m->iso) iso9660_core_destroy_volume(m->iso);
    m->volume = 0;
    m->iso = 0;
    m->block = 0;
    return FS_OK;
}

int mount_core_flush_all(void) {
    int result = FS_OK;
    for (unsigned i = 0; i < MOUNT_CAP; ++i) {
        if (!mounts[i].volume) continue;
        int rc = fat12_core_flush_volume(mounts[i].volume);
        if (rc != FS_OK) result = rc;
    }
    return result;
}

int mount_core_info(unsigned index, const char** device, const char** path, unsigned* fat_bits, int* writable) {
    if (index >= MOUNT_CAP || !mounts[index].block) return 0;
    *device = mounts[index].device;
    *path = mounts[index].path;
    *fat_bits = mounts[index].iso ? 0u : fat12_core_volume_type(mounts[index].volume);
    *writable = fat12_core_volume_writable(mounts[index].volume);
    return 1;
}

static const vfs_driver_t* path_driver(const char** path, mounted_volume_t** mount) {
    *mount = find_path(*path);
    if (!*mount) return root;
    *path += length((*mount)->path);
    if (!**path) *path = "/";
    if ((*mount)->iso) {
        iso9660_core_select_volume((*mount)->iso);
        return iso9660_core_driver();
    }
    fat12_core_select_volume((*mount)->volume);
    return fat12_core_driver();
}

static const vfs_driver_t* node_driver(uint32_t* node, mounted_volume_t** mount) {
    unsigned slot = *node >> MOUNT_SHIFT;
    *mount = 0;
    if (!slot) return root;
    if (slot > MOUNT_CAP || !mounts[slot - 1u].block) return 0;
    *mount = &mounts[slot - 1u];
    *node &= NODE_MASK;
    if ((*mount)->iso) {
        iso9660_core_select_volume((*mount)->iso);
        return iso9660_core_driver();
    }
    fat12_core_select_volume((*mount)->volume);
    return fat12_core_driver();
}

static const char* routed_cwd(void) { return root->get_cwd_path(); }

static int routed_change_dir(const char* path) {
    mounted_volume_t* m;
    const vfs_driver_t* d = path_driver(&path, &m);
    int rc = d->change_dir(path);
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_stat(const char* path, fs_stat_t* st) {
    mounted_volume_t* m;
    const vfs_driver_t* d = path_driver(&path, &m);
    int rc = d->stat(path, st);
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_list(const char* path, fs_dirent_t* entries, uint32_t cap, uint32_t* count) {
    mounted_volume_t* m;
    const vfs_driver_t* d = path_driver(&path, &m);
    int rc = d->list_dir(path, entries, cap, count);
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_read_file(const char* path, char* buffer, uint32_t cap, uint32_t* size) {
    mounted_volume_t* m;
    const vfs_driver_t* d = path_driver(&path, &m);
    int rc = d->read_file(path, buffer, cap, size);
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_open(const char* path, uint32_t flags, uint32_t* node) {
    mounted_volume_t* m;
    const vfs_driver_t* d = path_driver(&path, &m);
    int rc;
    if (m && !fat12_core_volume_writable(m->volume) && (flags & (FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC | FS_O_APPEND)))
        rc = FS_ERR_READ_ONLY;
    else {
        rc = d->open(path, flags, node);
        if (rc == FS_OK && m) {
            *node |= ((uint32_t)(m - mounts) + 1u) << MOUNT_SHIFT;
            ++m->open_count;
        }
    }
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_read(uint32_t node, uint32_t offset, char* buffer, uint32_t cap, uint32_t* size) {
    mounted_volume_t* m;
    const vfs_driver_t* d = node_driver(&node, &m);
    int rc = d ? d->read(node, offset, buffer, cap, size) : FS_ERR_INVALID;
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_write(uint32_t node, uint32_t offset, const char* buffer, uint32_t size, uint32_t* written) {
    mounted_volume_t* m;
    const vfs_driver_t* d = node_driver(&node, &m);
    int rc = d && d->write && (!m || fat12_core_volume_writable(m->volume)) ?
             d->write(node, offset, buffer, size, written) : FS_ERR_READ_ONLY;
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_size(uint32_t node, uint32_t* size) {
    mounted_volume_t* m;
    const vfs_driver_t* d = node_driver(&node, &m);
    int rc = d ? d->size(node, size) : FS_ERR_INVALID;
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_fstat(uint32_t node, fs_stat_t* st) {
    mounted_volume_t* m;
    const vfs_driver_t* d = node_driver(&node, &m);
    int rc = d ? d->fstat(node, st) : FS_ERR_INVALID;
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_close(uint32_t node) {
    mounted_volume_t* m;
    const vfs_driver_t* d = node_driver(&node, &m);
    fs_stat_t st;
    int rc = d && (!m || d->fstat(node, &st) == FS_OK) ? d->close(node) : FS_ERR_INVALID;
    if (rc == FS_OK && m && m->open_count) --m->open_count;
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_mkdir(const char* path) {
    mounted_volume_t* m;
    const vfs_driver_t* d = path_driver(&path, &m);
    int rc = d->make_dir && (!m || fat12_core_volume_writable(m->volume)) ?
             d->make_dir(path) : FS_ERR_READ_ONLY;
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_unlink(const char* path) {
    mounted_volume_t* m;
    const vfs_driver_t* d = path_driver(&path, &m);
    int rc = d->unlink && (!m || fat12_core_volume_writable(m->volume)) ?
             d->unlink(path) : FS_ERR_READ_ONLY;
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

static int routed_rmdir(const char* path) {
    for (unsigned i = 0; i < MOUNT_CAP; ++i)
        if (mounts[i].block && under(mounts[i].path, path)) return FS_ERR_BUSY;
    if (find_path(path) && cwd_busy(path)) return FS_ERR_BUSY;
    mounted_volume_t* m;
    const vfs_driver_t* d = path_driver(&path, &m);
    int rc = d->rmdir && (!m || fat12_core_volume_writable(m->volume)) ?
             d->rmdir(path) : FS_ERR_READ_ONLY;
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

int mount_core_pin_exec(uint32_t node) {
    mounted_volume_t* m;
    const vfs_driver_t* d = node_driver(&node, &m);
    int rc = FS_ERR_INVALID;
    if (d == fat12_core_driver()) rc = fat12_core_pin_exec(node);
    else if (d == ramfs_core_driver()) rc = ramfs_core_pin_exec(node);
    else if (d) rc = FS_OK;
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
    return rc;
}

void mount_core_unpin_exec(uint32_t node) {
    mounted_volume_t* m;
    const vfs_driver_t* d = node_driver(&node, &m);
    if (d == fat12_core_driver()) fat12_core_unpin_exec(node);
    else if (d == ramfs_core_driver()) ramfs_core_unpin_exec(node);
    fat12_core_select_volume(0);
    iso9660_core_select_volume(0);
}

static const vfs_driver_t routed_driver = {
    0, routed_cwd, routed_change_dir, routed_mkdir, routed_list,
    routed_read_file, routed_open, routed_read, routed_write, routed_size,
    routed_close, routed_stat, routed_fstat, routed_unlink, routed_rmdir
};

const vfs_driver_t* mount_core_driver(void) { return &routed_driver; }
