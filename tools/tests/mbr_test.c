#include <assert.h>
#include <string.h>
#include "block_core.h"

typedef struct {
    uint8_t mbr[512];
    uint32_t last_lba, last_count, writes;
} backend_t;

static int mock_read(block_device_t* dev, uint32_t lba, uint32_t count, void* buffer) {
    backend_t* disk = dev->ctx;
    disk->last_lba = lba;
    disk->last_count = count;
    if (!lba && count == 1) memcpy(buffer, disk->mbr, 512);
    return FS_OK;
}

static int mock_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* buffer) {
    backend_t* disk = dev->ctx;
    (void)buffer;
    disk->last_lba = lba;
    disk->last_count = count;
    ++disk->writes;
    return FS_OK;
}

static void put32(uint8_t* p, uint32_t n) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(n >> (8u * i));
}

static void set_partition(backend_t* disk, unsigned index, uint8_t type, uint32_t start, uint32_t count) {
    uint8_t* entry = disk->mbr + 446 + index * 16;
    memset(entry, 0, 16);
    entry[4] = type;
    put32(entry + 8, start);
    put32(entry + 12, count);
}

int main(void) {
    backend_t disk = {0}, bad = {0}, readonly = {0};
    block_device_t whole = {512, 10000, &disk, mock_read, mock_write};
    block_device_t invalid = {512, 10000, &bad, mock_read, mock_write};
    block_device_t ro = {512, 10000, &readonly, mock_read, 0};
    uint8_t buffer[1024] = {0};
    const char* name;
    block_device_t* part;
    assert(block_core_register_device("ata0", &whole) == FS_OK);
    assert(block_core_scan_mbr("ata0") == FS_ERR_NOT_FOUND);
    disk.mbr[510] = 0x55; disk.mbr[511] = 0xaa;
    set_partition(&disk, 0, 0x06, 2048, 1024);
    set_partition(&disk, 2, 0x83, 4096, 2048);
    set_partition(&disk, 3, 0x0f, 7000, 3000);
    assert(block_core_scan_mbr("ata0") == FS_OK);
    assert(block_core_device_count() == 3);
    part = block_core_find_device("ata0p1");
    assert(part && part->sector_count == 1024);
    assert(block_core_read(part, 7, 2, buffer) == FS_OK);
    assert(disk.last_lba == 2055 && disk.last_count == 2);
    assert(block_core_write(part, 1023, 1, buffer) == FS_OK);
    assert(disk.last_lba == 3071 && disk.writes == 1);
    assert(block_core_write(part, 1023, 2, buffer) != FS_OK && disk.writes == 1);
    assert(block_core_read(part, 1024, 1, buffer) != FS_OK);
    assert(!block_core_find_device("ata0p2") && !block_core_find_device("ata0p4"));
    assert(block_core_device_at(2, &name) == block_core_find_device("ata0p3"));
    assert(!strcmp(name, "ata0p3"));
    assert(block_core_scan_mbr("ata0") == FS_ERR_EXISTS);
    assert(block_core_scan_mbr("ata0p1") == FS_ERR_INVALID);
    assert(block_core_register_device("ata1", &invalid) == FS_OK);
    bad.mbr[510] = 0x55; bad.mbr[511] = 0xaa;
    set_partition(&bad, 0, 0x06, 100, 100);
    set_partition(&bad, 1, 0x83, 150, 100);
    assert(block_core_scan_mbr("ata1") == FS_ERR_INVALID);
    assert(!block_core_find_device("ata1p1"));
    set_partition(&bad, 1, 0x83, 9999, 2);
    assert(block_core_scan_mbr("ata1") == FS_ERR_INVALID);
    set_partition(&bad, 1, 0xee, 1, 9999);
    assert(block_core_scan_mbr("ata1") == FS_ERR_INVALID);
    assert(!block_core_find_device("ata1p1"));
    assert(block_core_register_device("ata2", &ro) == FS_OK);
    memcpy(readonly.mbr, disk.mbr, 512);
    assert(block_core_scan_mbr("ata2") == FS_OK);
    part = block_core_find_device("ata2p1");
    assert(part && !part->write);
    assert(block_core_write(part, 0, 1, buffer) == FS_ERR_READ_ONLY);
    return 0;
}
