#ifndef SYSTEM1_SWAP_STORAGE_CORE_H
#define SYSTEM1_SWAP_STORAGE_CORE_H

#include "block_core.h"

/* Find a validated swap area. The start is the first payload LBA and each
 * page occupies eight 512-byte sectors. Returns a negative POSIX error. */
int swap_storage_lookup(const char* name, block_device_t** out_device,
                        uint32_t* out_start_lba, uint32_t* out_page_count);

/* Bound the user-visible raw boot device to the FAT volume when it has a
 * reserved tail. The kernel's device retains its physical capacity. */
uint32_t swap_storage_visible_sectors(block_device_t* device);

#endif
