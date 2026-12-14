#include "block_core.h"

static block_device_t* g_root_device = 0;
static struct {
    char name[BLOCK_DEVICE_NAME_CAP];
    block_device_t device;
} devices[BLOCK_DEVICE_CAP];
static uint32_t device_count;

uint32_t block_core_device_count(void) {
    return device_count;
}

block_device_t* block_core_find_device(const char* name) {
    uint32_t i;
    if (!name) return 0;
    for (i = 0; i < device_count; ++i) {
        uint32_t j = 0;
        while (devices[i].name[j] && devices[i].name[j] == name[j]) ++j;
        if (devices[i].name[j] == name[j]) return &devices[i].device;
    }
    return 0;
}

int block_core_register_device(const char* name, const block_device_t* device) {
    uint32_t len = 0;
    uint32_t i;
    if (!name || !device || !device->read || device->sector_size != 512u ||
        !device->sector_count || device_count == BLOCK_DEVICE_CAP)
        return FS_ERR_INVALID;
    while (len < BLOCK_DEVICE_NAME_CAP && name[len]) ++len;
    if (!len || len == BLOCK_DEVICE_NAME_CAP) return FS_ERR_INVALID;
    if (block_core_find_device(name)) return FS_ERR_EXISTS;
    for (i = 0; i <= len; ++i) devices[device_count].name[i] = name[i];
    devices[device_count++].device = *device;
    return FS_OK;
}

void block_core_set_root_device(block_device_t* dev) {
    g_root_device = dev;
}

block_device_t* block_core_get_root_device(void) {
    return g_root_device;
}

int block_core_read(block_device_t* dev, uint32_t lba, uint32_t count, void* buffer) {
    if (dev == 0 || dev->read == 0 || buffer == 0 || count == 0u) {
        return FS_ERR_INVALID;
    }

    if (dev->sector_size != 512u) {
        return FS_ERR_INVALID;
    }

    if (dev->sector_count != 0u && (lba >= dev->sector_count || count > (dev->sector_count - lba))) {
        return FS_ERR_INVALID;
    }

    return dev->read(dev, lba, count, buffer);
}

int block_core_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* buffer) {
    if (dev == 0 || dev->write == 0 || buffer == 0 || count == 0u) {
        return FS_ERR_READ_ONLY;
    }

    if (dev->sector_size != 512u) {
        return FS_ERR_INVALID;
    }

    if (dev->sector_count != 0u && (lba >= dev->sector_count || count > (dev->sector_count - lba))) {
        return FS_ERR_INVALID;
    }

    return dev->write(dev, lba, count, buffer);
}
