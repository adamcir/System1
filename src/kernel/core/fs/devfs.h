#ifndef SYSTEM_DEVFS_H
#define SYSTEM_DEVFS_H
#include "fs_core.h"

#define DEVFS_CAP 24u
#define DEVFS_CHAR 0020000u
#define DEVFS_BLOCK 0060000u
#define DEVFS_TERMINAL 1u
#define DEVFS_SERIAL_TERMINAL 2u

typedef struct {
    int (*read)(void* ctx, uint32_t offset, char* out, uint32_t cap, uint32_t* got);
    int (*write)(void* ctx, uint32_t offset, const char* data, uint32_t len, uint32_t* written);
    int (*size)(void* ctx, uint32_t* size);
} devfs_ops_t;

/* Register a resident device after successful driver initialization.
 * IDs stay stable for the lifetime of the kernel; no unregister yet.
 */
int devfs_register(const char* name, uint32_t mode, uint32_t flags,
                   const devfs_ops_t* ops, void* ctx);
void devfs_init(void);
int devfs_lookup(const char* name);
const char* devfs_name(uint32_t id);
uint32_t devfs_count(void);
int devfs_is_terminal(uint32_t id);
int devfs_is_serial_terminal(uint32_t id);
int devfs_stat(uint32_t id, fs_stat_t* st);
int devfs_open(uint32_t id, uint32_t flags);
int devfs_read(uint32_t id, uint32_t offset, char* out, uint32_t cap, uint32_t* got);
int devfs_write(uint32_t id, uint32_t offset, const char* data, uint32_t len, uint32_t* written);
int devfs_size(uint32_t id, uint32_t* size);
#endif
