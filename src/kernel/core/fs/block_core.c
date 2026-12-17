#include "block_core.h"

static block_device_t* g_root_device = 0;
typedef struct {
    block_device_t* parent;
    uint32_t first_lba;
} partition_t;

static struct {
    char name[BLOCK_DEVICE_NAME_CAP];
    block_device_t device;
    partition_t partition;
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

block_device_t* block_core_device_at(uint32_t index, const char** name) {
    if (index >= device_count) return 0;
    if (name) *name = devices[index].name;
    return &devices[index].device;
}

static uint32_t mbr_u32(const uint8_t* value) {
    return (uint32_t)value[0] | (uint32_t)value[1] << 8 |
           (uint32_t)value[2] << 16 | (uint32_t)value[3] << 24;
}

static int partition_read(block_device_t* dev, uint32_t lba, uint32_t count, void* buffer) {
    partition_t* part = dev->ctx;
    return block_core_read(part->parent, part->first_lba + lba, count, buffer);
}

static int partition_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* buffer) {
    partition_t* part = dev->ctx;
    return block_core_write(part->parent, part->first_lba + lba, count, buffer);
}

int block_core_is_partition(const block_device_t* dev) {
    return dev && dev->read == partition_read;
}

static const block_device_t* whole_disk(const block_device_t* dev) {
    return block_core_is_partition(dev) ? ((const partition_t*)dev->ctx)->parent : dev;
}

int block_core_same_disk(const block_device_t* a, const block_device_t* b) {
    return a && b && whole_disk(a) == whole_disk(b);
}

static int mbr_extended(uint8_t type) {
    return type == 0x05u || type == 0x0fu || type == 0x85u;
}

int block_core_scan_mbr(const char* name) {
    block_device_t* parent = block_core_find_device(name);
    uint8_t sector[512];
    struct { uint32_t start, count; uint8_t type; } entries[4];
    char names[4][BLOCK_DEVICE_NAME_CAP];
    uint32_t len = 0, needed = 0;
    if (!parent || parent->read == partition_read) return FS_ERR_INVALID;
    while (name[len]) ++len;
    if (len + 2u >= BLOCK_DEVICE_NAME_CAP) return FS_ERR_INVALID;
    if (block_core_read(parent, 0u, 1u, sector) != FS_OK) return FS_ERR_INVALID;
    if (sector[510] != 0x55u || sector[511] != 0xaau) return FS_ERR_NOT_FOUND;

    /* Validate the complete table before publishing any partition. */
    for (uint32_t i = 0; i < 4u; ++i) {
        const uint8_t* entry = sector + 446u + i * 16u;
        uint32_t start = mbr_u32(entry + 8u), count = mbr_u32(entry + 12u);
        uint8_t type = entry[4];
        entries[i].start = start;
        entries[i].count = count;
        entries[i].type = type;
        if (type == 0xeeu) return FS_ERR_INVALID; /* GPT protective/hybrid MBR. */
        if (entry[0] != 0u && entry[0] != 0x80u) return FS_ERR_INVALID;
        if (!type) {
            if (start || count) return FS_ERR_INVALID;
            continue;
        }
        if (!start || !count || start >= parent->sector_count ||
            count > parent->sector_count - start) return FS_ERR_INVALID;
        for (uint32_t j = 0; j < i; ++j) {
            if (entries[j].type && start < entries[j].start + entries[j].count &&
                entries[j].start < start + count) return FS_ERR_INVALID;
        }
        if (mbr_extended(type)) continue;
        for (uint32_t j = 0; j < len; ++j) names[i][j] = name[j];
        names[i][len] = 'p';
        names[i][len + 1u] = (char)('1' + i);
        names[i][len + 2u] = 0;
        if (block_core_find_device(names[i])) return FS_ERR_EXISTS;
        ++needed;
    }
    if (needed > BLOCK_DEVICE_CAP - device_count) return FS_ERR_NO_SPACE;
    for (uint32_t i = 0; i < 4u; ++i) {
        partition_t* part;
        block_device_t dev;
        if (!entries[i].type || mbr_extended(entries[i].type)) continue;
        part = &devices[device_count].partition;
        part->parent = parent;
        part->first_lba = entries[i].start;
        dev = (block_device_t){512u, entries[i].count, part, partition_read,
                              parent->write ? partition_write : 0};
        (void)block_core_register_device(names[i], &dev);
    }
    return FS_OK;
}
