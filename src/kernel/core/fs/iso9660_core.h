#ifndef SYSTEM1_COMMON_ISO9660_CORE_H
#define SYSTEM1_COMMON_ISO9660_CORE_H

#include "block_core.h"
#include "vfs_core.h"

typedef struct iso9660_volume iso9660_volume_t;
int iso9660_core_create_volume(block_device_t* dev, iso9660_volume_t** out);
void iso9660_core_select_volume(iso9660_volume_t* selected);
void iso9660_core_destroy_volume(iso9660_volume_t* selected);
int iso9660_core_mount(block_device_t* dev);
const vfs_driver_t* iso9660_core_driver(void);

#endif
