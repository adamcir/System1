#include "fs_core.h"
#include "block_core.h"
#include "fat12_core.h"
#include "iso9660_core.h"
#include "posix.h"
#include "process_core.h"
#include "account_core.h"
#include "ramfs_core.h"
#include "vfs_core.h"
#include "floppy_controller.h"
#include "paging.h"
#include "pseudo_fs.h"

static const vfs_driver_t* g_root_driver = 0;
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
    uint32_t boot_drive;
    uint32_t kernel_load_addr;
    uint32_t kernel_size_bytes;
    uint32_t boot_sector_addr;
    uint32_t fat_addr;
    uint32_t root_dir_addr;
    uint32_t fat_lba;
    uint32_t fat_sectors;
    uint32_t root_lba;
    uint32_t root_sectors;
    uint32_t floppy_image_addr;
} fs_floppy_boot_info_t;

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
static fs_floppy_boot_info_t g_boot_floppy_info_copy;
static fs_floppy_boot_info_t* g_boot_floppy_info = 0;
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
    fs_floppy_boot_info_t* info = (fs_floppy_boot_info_t*)dev->ctx;

    if (info == 0 || buffer == 0) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < count; ++i) {
        uint32_t current_lba = lba + i;
        uint8_t* dst = out + (i * 512u);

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
            int rc = floppy_controller_read_sector(dst, current_lba);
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
    fs_floppy_boot_info_t* info = (fs_floppy_boot_info_t*)dev->ctx;

    if (info == 0 || buffer == 0) {
        return FS_ERR_INVALID;
    }

    for (i = 0u; i < count; ++i) {
        uint32_t current_lba = lba + i;
        const uint8_t* src = in + (i * 512u);
        int rc;

        if (current_lba == 0u && info->boot_sector_addr != 0u) {
            fs_copy_bytes((uint8_t*)(uintptr_t)info->boot_sector_addr, src, 512u);
        } else if (current_lba >= info->fat_lba && current_lba < (info->fat_lba + info->fat_sectors)) {
            uint32_t offset = (current_lba - info->fat_lba) * 512u;
            fs_copy_bytes((uint8_t*)((uintptr_t)info->fat_addr + offset), src, 512u);
        } else if (current_lba >= info->root_lba && current_lba < (info->root_lba + info->root_sectors)) {
            uint32_t offset = (current_lba - info->root_lba) * 512u;
            fs_copy_bytes((uint8_t*)((uintptr_t)info->root_dir_addr + offset), src, 512u);
        }

        rc = floppy_controller_write_sector(src, current_lba);
        if (rc != FS_OK) {
            return rc;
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
    g_boot_floppy_device.sector_size = 512u;
    g_boot_floppy_device.sector_count = 2880u;
    g_boot_floppy_device.ctx = g_boot_floppy_info;
    g_boot_floppy_device.read = fs_cached_floppy_read;
    g_boot_floppy_device.write = fs_cached_floppy_write;
    block_core_set_root_device(&g_boot_floppy_device);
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
            comp[comp_len++] = *cursor++;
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
        g_root_driver == 0 || g_root_driver->stat == 0 || g_root_driver->read_file == 0) {
        return FS_ERR_INVALID;
    }

    rc = g_root_driver->stat(full_path, &st);
    if (rc != FS_OK) {
        return rc;
    }
    if ((st.mode & FS_MODE_FILE) == 0u || st.size <= FS_SYMLINK_PREFIX_LEN ||
        st.size >= (uint32_t)sizeof(g_symlink_buffer)) {
        return FS_ERR_INVALID;
    }

    rc = g_root_driver->read_file(full_path, g_symlink_buffer,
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

/* Conservative path policy until filesystem ownership and ACLs exist. */
static int fs_path_under(const char* path,const char* dir) {
    while(*dir && *dir==*path){++dir;++path;}
    return !*dir && (!*path||*path=='/');
}
static int fs_user_allowed(const char* path,int write,int listing) {
    system1_user_t u;
    const char* p;
    if(process_core_current()->uid==0u)return 1;
    if(account_core_info(&u)<0)return 0;
    for(p=path;*p;++p){
        if((unsigned char)*p<32u||*p=='\\')return 0;
        if((*p=='.'||*p==' ') && (!p[1]||p[1]=='/'))return 0;
    }
    if(fs_path_under(path,u.home))
        return !write || !fs_streq_local(path,u.home);
    if(write)return fs_streq_local(path,"/dev/null")||fs_streq_local(path,"/dev/zero");
    if(fs_path_under(path,"/bin")||fs_path_under(path,"/proc"))return 1;
    if(listing&&(fs_streq_local(path,"/")||fs_streq_local(path,"/etc")||
       fs_streq_local(path,"/home")||fs_streq_local(path,"/dev")))return 1;
    return fs_streq_local(path,"/etc/motd")||fs_streq_local(path,"/etc/msh.cfg")||
           fs_streq_local(path,"/etc/profile.msh")||fs_streq_local(path,"/etc/kernel.cfg")||
           fs_streq_local(path,"/etc/shells")||fs_streq_local(path,"/etc/hostname")||
           fs_streq_local(path,"/dev/null")||fs_streq_local(path,"/dev/zero")||
           fs_streq_local(path,"/dev/rtc0");
}

/* Fixed internal credential writer, authorized by the account subsystem. */
int fs_core_store_shadow(const void* data,uint32_t size) {
    uint32_t node,wrote=0;int rc;
    if(!g_root_driver||!g_root_driver->open||!g_root_driver->write)return FS_ERR_READ_ONLY;
    rc=g_root_driver->open("/etc/shadow",FS_O_WRONLY|FS_O_CREAT|FS_O_TRUNC,&node);
    if(rc!=FS_OK)return rc;
    rc=g_root_driver->write(node,0,(const char*)data,size,&wrote);
    (void)g_root_driver->close(node);
    return rc==FS_OK&&wrote!=size?FS_ERR_INVALID:rc;
}

int fs_core_init_ramfs(void) {
    int rc;

    g_root_driver = 0;
    g_media_driver = 0;
    g_media_kind = FS_MEDIA_NONE;
    rc = ramfs_core_init();
    if (rc != FS_OK) {
        return rc;
    }

    g_root_driver = ramfs_core_driver();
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
    g_root_driver = g_media_driver;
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
    (void)write_changes;
    return FS_OK;
}

const char* fs_core_get_cwd_path(void) {
    process_t* current = process_core_current();

    if (current != 0 && current->cwd[0] != '\0') {
        return current->cwd;
    }

    if (g_root_driver == 0 || g_root_driver->get_cwd_path == 0) {
        return "/";
    }

    return g_root_driver->get_cwd_path();
}

int fs_core_change_dir(const char* path) {
    char full_path[FS_PATH_CAP];
    char resolved[FS_PATH_CAP];
    int rc;

    if (g_root_driver == 0 || g_root_driver->change_dir == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (!fs_user_allowed(full_path,0,1)) return FS_ERR_ACCESS;
    rc = fs_resolve_final_symlink(full_path, resolved, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (!fs_user_allowed(resolved,0,1)) return FS_ERR_ACCESS;
    rc = pseudo_fs_is_path(resolved) ?
         pseudo_fs_change_dir(resolved) : g_root_driver->change_dir(resolved);
    if (rc != FS_OK) {
        return rc;
    }

    process_core_set_cwd(process_core_current(), resolved);
    return FS_OK;
}

int fs_core_make_dir(const char* path) {
    char full_path[FS_PATH_CAP];
    int rc;

    if (g_root_driver == 0 || g_root_driver->make_dir == 0) {
        return FS_ERR_READ_ONLY;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }
    if (!fs_user_allowed(full_path,1,0)) return FS_ERR_ACCESS;

    if (pseudo_fs_is_path(full_path)) return FS_ERR_READ_ONLY;
    return g_root_driver->make_dir(full_path);
}

int fs_core_list_dir(const char* path, fs_dirent_t* entries, uint32_t cap, uint32_t* out_count) {
    char full_path[FS_PATH_CAP];
    int rc;

    if (g_root_driver == 0 || g_root_driver->list_dir == 0) {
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
    rc = g_root_driver->list_dir(full_path, entries, cap, out_count);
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

    if (!fs_user_allowed(full_path,0,0)) return FS_ERR_ACCESS;
    if (pseudo_fs_is_path(full_path))
        return pseudo_fs_read_file(full_path, buffer, cap, out_size);
    if (g_root_driver == 0 || g_root_driver->read_file == 0) {
        return FS_ERR_INVALID;
    }

    {
        char resolved[FS_PATH_CAP];
        rc = fs_resolve_final_symlink(full_path, resolved, FS_PATH_CAP);
        if (rc != FS_OK) {
            return rc;
        }
        if (!fs_user_allowed(resolved,0,0)) return FS_ERR_ACCESS;
        return g_root_driver->read_file(resolved, buffer, cap, out_size);
    }
}

int fs_core_open(const char* path, uint32_t flags, uint32_t* out_node_id) {
    char full_path[FS_PATH_CAP];
    int rc;
    int writing = (flags & FS_O_WRONLY) || (flags & (FS_O_CREAT|FS_O_TRUNC|FS_O_APPEND));

    if (path == 0 || out_node_id == 0) {
        return FS_ERR_INVALID;
    }

    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) {
        return rc;
    }

    if (!fs_user_allowed(full_path,writing,0)) return FS_ERR_ACCESS;
    if (pseudo_fs_is_path(full_path))
        return pseudo_fs_open(full_path, flags, out_node_id);
    if (g_root_driver == 0 || g_root_driver->open == 0) {
        return FS_ERR_INVALID;
    }

    {
        char resolved[FS_PATH_CAP];

        if ((flags & FS_O_CREAT) != 0u) {
            return g_root_driver->open(full_path, flags, out_node_id);
        }

        rc = fs_resolve_final_symlink(full_path, resolved, FS_PATH_CAP);
        if (rc != FS_OK) {
            return rc;
        }
        if (!fs_user_allowed(resolved,writing,0)) return FS_ERR_ACCESS;
        return g_root_driver->open(resolved, flags, out_node_id);
    }
}

int fs_core_read(uint32_t node_id, uint32_t offset, char* buffer, uint32_t cap, uint32_t* out_size) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_read(node_id, offset, buffer, cap, out_size);
    if (g_root_driver == 0 || g_root_driver->read == 0) {
        return FS_ERR_INVALID;
    }

    return g_root_driver->read(node_id, offset, buffer, cap, out_size);
}

int fs_core_write(uint32_t node_id, uint32_t offset, const char* buffer, uint32_t size, uint32_t* out_written) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_write(node_id, offset, buffer, size, out_written);
    if (g_root_driver == 0 || g_root_driver->write == 0) {
        return FS_ERR_READ_ONLY;
    }

    return g_root_driver->write(node_id, offset, buffer, size, out_written);
}

int fs_core_size(uint32_t node_id, uint32_t* out_size) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_size(node_id, out_size);
    if (g_root_driver == 0 || g_root_driver->size == 0) {
        return FS_ERR_INVALID;
    }

    return g_root_driver->size(node_id, out_size);
}

int fs_core_close(uint32_t node_id) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_close(node_id);
    if (g_root_driver == 0 || g_root_driver->close == 0) {
        return FS_OK;
    }

    return g_root_driver->close(node_id);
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

    if (pseudo_fs_is_path(full_path)) return pseudo_fs_stat(full_path, out_stat);
    if (g_root_driver == 0 || g_root_driver->stat == 0) {
        return FS_ERR_INVALID;
    }

    {
        char resolved[FS_PATH_CAP];
        rc = fs_resolve_final_symlink(full_path, resolved, FS_PATH_CAP);
        if (rc != FS_OK) {
            return rc;
        }
        return g_root_driver->stat(resolved, out_stat);
    }
}

int fs_core_fstat(uint32_t node_id, fs_stat_t* out_stat) {
    if (PSEUDO_IS_FD(node_id)) return pseudo_fs_fstat(node_id, out_stat);
    if (g_root_driver == 0 || g_root_driver->fstat == 0) {
        return FS_ERR_INVALID;
    }

    return g_root_driver->fstat(node_id, out_stat);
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
    if (!fs_user_allowed(full_path,1,0)) return FS_ERR_ACCESS;

    if (pseudo_fs_is_path(full_path)) return FS_ERR_READ_ONLY;
    if (g_root_driver == 0 || g_root_driver->unlink == 0) {
        return FS_ERR_READ_ONLY;
    }

    return g_root_driver->unlink(full_path);
}

int fs_core_rmdir(const char* path) {
    char full_path[FS_PATH_CAP];
    int rc;
    if (!path || !g_root_driver || !g_root_driver->rmdir) return FS_ERR_READ_ONLY;
    rc = fs_core_normalize_path(fs_core_get_cwd_path(), path, full_path, FS_PATH_CAP);
    if (rc != FS_OK) return rc;
    if (!fs_user_allowed(full_path,1,0)) return FS_ERR_ACCESS;
    if (full_path[0] == '/' && full_path[1] == '\0') return FS_ERR_INVALID;
    if (pseudo_fs_is_path(full_path)) return FS_ERR_READ_ONLY;
    return g_root_driver->rmdir(full_path);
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
    if (!fs_user_allowed(full_path,1,0)) return FS_ERR_ACCESS;
    if (g_root_driver == 0 || g_root_driver->open == 0 || g_root_driver->write == 0) {
        return FS_ERR_READ_ONLY;
    }

    for (i = 0u; i < FS_SYMLINK_PREFIX_LEN; ++i) {
        data[i] = FS_SYMLINK_PREFIX[i];
    }
    for (i = 0u; i < target_len; ++i) {
        data[FS_SYMLINK_PREFIX_LEN + i] = target[i];
    }

    rc = g_root_driver->open(full_path, FS_O_CREAT | FS_O_TRUNC | FS_O_WRONLY, &node_id);
    if (rc != FS_OK) {
        return rc;
    }

    rc = g_root_driver->write(node_id, 0u, data,
                              FS_SYMLINK_PREFIX_LEN + target_len, &written);
    (void)g_root_driver->close(node_id);
    if (rc != FS_OK) {
        return rc;
    }
    return (written == FS_SYMLINK_PREFIX_LEN + target_len) ? FS_OK : FS_ERR_INVALID;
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
