#ifndef SYSTEM1_COMMON_FS_CORE_H
#define SYSTEM1_COMMON_FS_CORE_H

#include "types.h"
#include "system1/permissions.h"

#ifndef SYSTEM1_FS_SHARED_DECLS
#define SYSTEM1_FS_SHARED_DECLS

#define FS_NAME_CAP 24u
#define FS_PATH_CAP 128u

#define FS_NODE_DIR 1u
#define FS_NODE_FILE 2u
#define FS_NODE_SYMLINK 3u

#define FS_MODE_CHAR 0020000u
#define FS_MODE_DIR  0040000u
#define FS_MODE_FILE 0100000u
#define FS_MODE_SYMLINK 0120000u

#define FS_OK 0
#define FS_ERR_NOT_FOUND -1
#define FS_ERR_EXISTS -2
#define FS_ERR_NOT_DIR -3
#define FS_ERR_INVALID -4
#define FS_ERR_NO_SPACE -5
#define FS_ERR_READ_ONLY -6
#define FS_ERR_IS_DIR -7
#define FS_ERR_NOT_EMPTY -8

#define FS_O_RDONLY 0x0001u
#define FS_O_WRONLY 0x0002u
#define FS_O_RDWR   0x0003u
#define FS_O_CREAT  0x0100u
#define FS_O_TRUNC  0x0200u
#define FS_O_APPEND 0x0400u

#define FS_SEEK_SET 0u
#define FS_SEEK_CUR 1u
#define FS_SEEK_END 2u

typedef struct {
    const char* name;
    uint8_t type;
} fs_dirent_t;

typedef struct {
    uint32_t mode;
    uint32_t size;
} fs_stat_t;

typedef struct {
    uint32_t node_cap;
    uint32_t node_used;
    uint32_t dir_nodes;
    uint32_t file_nodes;
    uint32_t reserved_file_bytes;
    uint32_t used_file_bytes;
    uint32_t data_slot_cap;
    uint32_t data_slot_used;
    uint32_t data_slot_bytes;
} ramfs_stats_t;

typedef struct {
    ramfs_stats_t ramfs;
    uint32_t dirty_dir_count;
    uint32_t dirty_file_count;
    uint32_t boot_media_kind;
    uint32_t boot_media_buffer_bytes;
    uint32_t block_cache_bytes;
    uint32_t largest_fs_scratch_bytes;
} fs_core_stats_t;

#endif

#define FS_ERR_ACCESS -9
#define FS_ERR_BUSY -10
int fs_core_mount(const char* device, const char* path, int writable);
int fs_core_umount(const char* path);
int fs_core_init(void);
int fs_core_store_shadow(const void* data,uint32_t size);
int fs_core_store_metadata(const char* path,const void* data,uint32_t size);
void fs_core_perm_init(void);
int fs_core_get_perm(const char* path,system1_file_perm_t* out);
int fs_core_get_lperm(const char* path,system1_file_perm_t* out);
int fs_core_chmod(const char* path,uint32_t mode);
int fs_core_chown(const char* path,uint32_t uid,uint32_t gid);
int fs_core_access(const char* path,uint32_t bits);
int fs_core_init_ramfs(void);
int fs_core_mount_boot_media(void);
void fs_core_set_boot_context(uint32_t boot_magic, uint32_t boot_info_ptr);
uint8_t fs_core_has_pending_changes(void);
int fs_core_shutdown(uint8_t write_changes);
const char* fs_core_get_cwd_path(void);
int fs_core_change_dir(const char* path);
int fs_core_make_dir(const char* path);
int fs_core_list_dir(const char* path, fs_dirent_t* entries, uint32_t cap, uint32_t* out_count);
int fs_core_read_file(const char* path, char* buffer, uint32_t cap, uint32_t* out_size);
int fs_core_to_errno(int rc);
int fs_core_normalize_path(const char* cwd, const char* path, char* out, uint32_t out_cap);
int fs_core_open(const char* path, uint32_t flags, uint32_t* out_node_id);
int fs_core_read(uint32_t node_id, uint32_t offset, char* buffer, uint32_t cap, uint32_t* out_size);
int fs_core_write(uint32_t node_id, uint32_t offset, const char* buffer, uint32_t size, uint32_t* out_written);
int fs_core_size(uint32_t node_id, uint32_t* out_size);
int fs_core_close(uint32_t node_id);
int fs_core_stat(const char* path, fs_stat_t* out_stat);
int fs_core_fstat(uint32_t node_id, fs_stat_t* out_stat);
int fs_core_pin_exec(uint32_t node_id);
void fs_core_unpin_exec(uint32_t node_id);
int fs_core_unlink(const char* path);
int fs_core_rmdir(const char* path);
int fs_core_symlink(const char* target, const char* linkpath);
int fs_core_readlink(const char* path, char* buffer, uint32_t cap, uint32_t* out_size);
void fs_core_get_stats(fs_core_stats_t* out_stats);
uint8_t fs_core_is_writable(void);
const char* fs_core_root_type(void);

#endif
