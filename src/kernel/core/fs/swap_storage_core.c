#include "swap_storage_core.h"
#include "posix_errno.h"

#define SECTOR_BYTES 512u
#define SECTORS_PER_PAGE 8u
#define FLOPPY_SECTORS 2880u

static int swap_is_floppy(const char* name) {
    const char* expected = "floppy";
    while (*expected && *expected == *name) { ++expected; ++name; }
    return *expected == *name;
}

static uint32_t read_le16(const uint8_t* value) {
    return (uint32_t)value[0] | (uint32_t)value[1] << 8;
}

static uint32_t read_le32(const uint8_t* value) {
    return read_le16(value) | read_le16(value + 2) << 16;
}

static int floppy_volume_sectors(block_device_t* device, uint32_t* out) {
    uint8_t sector[SECTOR_BYTES];
    uint32_t sectors;
    if (device->sector_count != FLOPPY_SECTORS) return -POSIX_EINVAL;
    if (block_core_read(device, 0, 1, sector) != FS_OK) return -POSIX_EIO;
    if (read_le16(sector + 11) != SECTOR_BYTES || sector[510] != 0x55 ||
        sector[511] != 0xaa) return -POSIX_EINVAL;
    sectors = read_le16(sector + 19);
    if (!sectors) sectors = read_le32(sector + 32);
    if (!sectors || sectors > device->sector_count) return -POSIX_EINVAL;
    *out = sectors;
    return 0;
}

uint32_t swap_storage_visible_sectors(block_device_t* device) {
    uint32_t sectors;
    if (!device) return 0;
    if (!device->write || device->sector_count != FLOPPY_SECTORS) return device->sector_count;
    return floppy_volume_sectors(device, &sectors) == 0 ? sectors : 0u;
}

int swap_storage_lookup(const char* name, block_device_t** out_device,
                        uint32_t* out_start_lba, uint32_t* out_page_count) {
    static const char magic[] = "S1SWAP1";
    uint8_t sector[SECTOR_BYTES];
    block_device_t* device;
    uint32_t marker = 0;
    uint32_t pages;
    uint32_t i;
    int floppy;

    if (!name || !out_device || !out_start_lba || !out_page_count) return -POSIX_EINVAL;
    floppy = swap_is_floppy(name);
    device = floppy ? block_core_get_root_device() : block_core_find_device(name);
    if (floppy && (!device || !device->write || device->sector_count != FLOPPY_SECTORS))
        device = block_core_find_device("fd0");
    /* The canonical floppy name prevents overlapping aliases to FAT root. */
    if (!floppy && name[0]=='f' && name[1]=='d' && name[2]=='0' && !name[3])
        return -POSIX_EINVAL;
    if (!device) return -POSIX_ENOENT;
    if (!device->write) return -POSIX_EROFS;
    if (device->sector_size != SECTOR_BYTES || device->sector_count < 1u + SECTORS_PER_PAGE)
        return -POSIX_EINVAL;

    if (floppy) {
        int rc = floppy_volume_sectors(device, &marker);
        if (rc != 0) {
            /* Only an unmounted standalone floppy may have its swap
               signature in sector zero. Mounted FAT media require a tail. */
            if (device == block_core_get_root_device()) return rc;
            marker = 0;
        }
        if (marker >= device->sector_count) return -POSIX_ENOENT;
    }

    if (block_core_read(device, marker, 1, sector) != FS_OK) return -POSIX_EIO;
    for (i = 0; i < sizeof(magic); ++i)
        if (sector[i] != (uint8_t)magic[i]) return -POSIX_ENOENT;
    pages = read_le32(sector + sizeof(magic));
    if (!pages || pages > (device->sector_count - marker - 1u) / SECTORS_PER_PAGE)
        return -POSIX_EINVAL;
    for (i = sizeof(magic) + 4u; i < SECTOR_BYTES; ++i)
        if (sector[i]) return -POSIX_EINVAL;
    *out_device = device;
    *out_start_lba = marker + 1u;
    *out_page_count = pages;
    return 0;
}
