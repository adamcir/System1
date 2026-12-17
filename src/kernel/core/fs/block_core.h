#ifndef SYSTEM1_COMMON_BLOCK_CORE_H
#define SYSTEM1_COMMON_BLOCK_CORE_H

#include "types.h"
#include "fs_core.h"

typedef struct block_device block_device_t;
#define BLOCK_DEVICE_NAME_CAP 8u
#define BLOCK_DEVICE_CAP 24u

struct block_device {
    uint32_t sector_size;
    uint32_t sector_count;
    void* ctx;
    int (*read)(block_device_t* dev, uint32_t lba, uint32_t count, void* buffer);
    int (*write)(block_device_t* dev, uint32_t lba, uint32_t count, const void* buffer);
};

void block_core_set_root_device(block_device_t* dev);
block_device_t* block_core_get_root_device(void);
int block_core_register_device(const char* name, const block_device_t* device);
block_device_t* block_core_find_device(const char* name);
uint32_t block_core_device_count(void);
block_device_t* block_core_device_at(uint32_t index, const char** name);
/* Discover primary MBR partitions on a registered whole disk. */
int block_core_scan_mbr(const char* name);
int block_core_is_partition(const block_device_t* dev);
int block_core_same_disk(const block_device_t* a, const block_device_t* b);
int block_core_read(block_device_t* dev, uint32_t lba, uint32_t count, void* buffer);
int block_core_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* buffer);

#endif
