#include <assert.h>
#include <string.h>

#include "block_core.h"
#include "posix_errno.h"
#include "swap_core.h"

#define PAGE_BYTES 4096u
#define SECTOR_BYTES 512u
#define DISK_SECTORS 17u

static unsigned char media[2][DISK_SECTORS * SECTOR_BYTES];
static unsigned char page[PAGE_BYTES] __attribute__((aligned(PAGE_BYTES)));
static unsigned char check[PAGE_BYTES] __attribute__((aligned(PAGE_BYTES)));
static unsigned char scratch[PAGE_BYTES] __attribute__((aligned(PAGE_BYTES)));
static unsigned char bitmaps[2], bitmap_in_use[2];
static int fail_reads, fail_writes, fail_restore;
static uint32_t live_slot;
static uint32_t migrated_slot;

void* kmalloc_core(uint32_t size) {
    uint32_t i;
    assert(size == 1u);
    for (i = 0u; i < 2u; ++i) {
        if (bitmap_in_use[i]) continue;
        bitmap_in_use[i] = 1u;
        return &bitmaps[i];
    }
    return 0;
}

void kfree_core(void* ptr) {
    unsigned char* bitmap = ptr;
    assert(bitmap == &bitmaps[0] || bitmap == &bitmaps[1]);
    bitmap_in_use[bitmap - bitmaps] = 0u;
}
void* mm_core_alloc_page(void) { return scratch; }
void mm_core_free_page(void* ptr) { assert(ptr == scratch); }

static int disk_read(block_device_t* dev, uint32_t lba, uint32_t count, void* buf) {
    if (fail_reads != 0 && dev->ctx == media[0]) return FS_ERR_INVALID;
    memcpy(buf, (char*)dev->ctx + lba * SECTOR_BYTES, count * SECTOR_BYTES);
    return FS_OK;
}

static int disk_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* buf) {
    if (fail_writes != 0 && dev->ctx == media[1]) return FS_ERR_INVALID;
    memcpy((char*)dev->ctx + lba * SECTOR_BYTES, buf, count * SECTOR_BYTES);
    return FS_OK;
}

int swap_storage_lookup(const char* name, block_device_t** out_device,
                        uint32_t* out_start_lba, uint32_t* out_page_count) {
    static block_device_t disks[2] = {
        {SECTOR_BYTES, DISK_SECTORS, media[0], disk_read, disk_write},
        {SECTOR_BYTES, DISK_SECTORS, media[1], disk_read, disk_write},
    };
    if (strcmp(name, "floppy") == 0 || strcmp(name, "alias") == 0)
        *out_device = &disks[0];
    else if (strcmp(name, "ata0") == 0)
        *out_device = &disks[1];
    else
        return -POSIX_ENOENT;
    *out_start_lba = 1u;
    *out_page_count = 2u;
    return 0;
}

static int move_slot(uint32_t old_slot, uint32_t new_slot, const void* data) {
    assert(old_slot == live_slot);
    assert(memcmp(page, data, PAGE_BYTES) == 0);
    if (new_slot == 0u && fail_restore) return -POSIX_ENOSPC;
    live_slot = new_slot;
    return 0;
}

static int move_if_possible(uint32_t old_slot, uint32_t new_slot, const void* data) {
    assert(memcmp(page, data, PAGE_BYTES) == 0);
    if (new_slot == 0u) return -POSIX_ENOSPC;
    assert(old_slot == live_slot);
    migrated_slot = new_slot;
    return 0;
}

int main(void) {
    uint32_t total, used, extra, filler, rejected = 0u;

    memset(page, 0xA6, sizeof(page));
    assert(swap_alloc_write(page, &rejected) == -POSIX_ENOSPC);
    assert(swap_enable_area("unknown") == -POSIX_ENOENT);
    assert(swap_enable_area("floppy") == 0);
    assert(swap_enable_area("alias") == -POSIX_EEXIST);
    assert(swap_enable_area("floppy") == -POSIX_EEXIST);
    assert(swap_alloc_write(page, &live_slot) == 0 && live_slot != 0u);
    assert(swap_alloc_write(page, &extra) == 0 && extra != live_slot);
    assert(swap_alloc_write(page, &rejected) == -POSIX_ENOSPC && rejected == 0u);
    swap_free(extra);
    assert(swap_read(extra, check) == -POSIX_EINVAL);
    assert(swap_area_stats("floppy", &total, &used) == 0 && total == 2u && used == 1u);

    assert(swap_enable_area("ata0") == 0);
    fail_reads = 1;
    assert(swap_disable_area("floppy", move_slot) == -POSIX_EIO);
    assert(swap_area_stats("floppy", &total, &used) == 0 && used == 1u);
    fail_reads = 0;
    fail_writes = 1;
    fail_restore = 1;
    assert(swap_disable_area("floppy", move_slot) < 0);
    assert(swap_area_stats("ata0", &total, &used) == 0 && used == 0u);
    assert(swap_area_stats("floppy", &total, &used) == 0 && used == 1u);
    fail_writes = 0;
    assert(swap_disable_area("floppy", move_slot) == 0);
    assert(swap_area_stats("floppy", &total, &used) == -POSIX_ENOENT);
    assert(swap_area_stats("ata0", &total, &used) == 0 && used == 1u);
    assert(swap_read(live_slot, check) == 0 && memcmp(page, check, PAGE_BYTES) == 0);
    assert(swap_disable_area("ata0", move_slot) == -POSIX_ENOSPC);
    fail_restore = 0;
    assert(swap_disable_area("ata0", move_slot) == 0 && live_slot == 0u);
    assert(swap_enable_area("floppy") == 0);
    assert(swap_disable_area("floppy", 0) == 0);

    assert(swap_enable_area("floppy") == 0);
    assert(swap_alloc_write(page, &live_slot) == 0);
    assert(swap_alloc_write(page, &extra) == 0);
    assert(swap_enable_area("ata0") == 0);
    assert(swap_alloc_write(page, &filler) == 0);
    assert(swap_disable_area("floppy", move_if_possible) == -POSIX_ENOSPC);
    assert(swap_area_stats("floppy", &total, &used) == 0 && used == 1u);
    assert(swap_area_stats("ata0", &total, &used) == 0 && used == 2u);
    assert(swap_read(live_slot, check) == -POSIX_EINVAL);
    assert(swap_read(extra, check) == 0 && memcmp(page, check, PAGE_BYTES) == 0);
    assert(swap_read(migrated_slot, check) == 0 && memcmp(page, check, PAGE_BYTES) == 0);
    swap_free(filler);
    live_slot = extra;
    assert(swap_disable_area("floppy", move_slot) == 0);
    swap_free(live_slot);
    swap_free(migrated_slot);
    assert(swap_disable_area("ata0", 0) == 0);
    return 0;
}
