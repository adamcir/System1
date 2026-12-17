#ifndef SYSTEM1_MOUNT_CORE_H
#define SYSTEM1_MOUNT_CORE_H

#include "vfs_core.h"

#define MOUNT_CAP 4u

void mount_core_set_root(const vfs_driver_t* driver);
const vfs_driver_t* mount_core_driver(void);
int mount_core_add(const char* device, const char* path, int writable);
int mount_core_remove(const char* path);
int mount_core_flush_all(void);
int mount_core_contains(const char* path);
int mount_core_writable(const char* path);
int mount_core_pin_exec(uint32_t node);
void mount_core_unpin_exec(uint32_t node);
int mount_core_info(unsigned index, const char** device, const char** path, unsigned* fat_bits, int* writable);

#endif
