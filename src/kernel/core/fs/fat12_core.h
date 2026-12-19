#ifndef SYSTEM1_COMMON_FAT12_CORE_H
#define SYSTEM1_COMMON_FAT12_CORE_H

#include "block_core.h"
#include "vfs_core.h"

typedef struct fat12_volume fat12_volume_t;
int fat12_core_mount(block_device_t* dev);
int fat12_core_enable_ram_index(const uint8_t* fat, uint32_t bytes);
void fat12_core_invalidate_ram_index(void);
int fat12_core_create_volume(block_device_t* dev, fat12_volume_t** out);
void fat12_core_select_volume(fat12_volume_t* volume);
int fat12_core_enable_write(fat12_volume_t* volume);
int fat12_core_volume_writable(const fat12_volume_t* volume);
int fat12_core_flush_volume(fat12_volume_t* volume);
unsigned fat12_core_volume_type(const fat12_volume_t* volume);
void fat12_core_destroy_volume(fat12_volume_t* volume);
int fat12_core_pin_exec(uint32_t node_id);
void fat12_core_unpin_exec(uint32_t node_id);
int fat12_core_create_dir_in_image(uint8_t* image, uint32_t image_size, const char* path);
int fat12_core_write_file_in_image(uint8_t* image, uint32_t image_size, const char* path, const char* data, uint32_t size);
int fat12_core_create_dir_on_device(block_device_t* dev, const char* path);
int fat12_core_write_file_on_device(block_device_t* dev, const char* path, const char* data, uint32_t size);
int fat12_core_unlink_on_device(block_device_t* dev, const char* path);
uint32_t fat12_core_buffer_bytes(void);
const vfs_driver_t* fat12_core_driver(void);

#endif
