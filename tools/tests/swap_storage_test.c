#include <assert.h>
#include "swap_storage_core.h"
#include "posix_errno.h"

typedef struct {
    uint8_t boot[512];
    uint8_t marker[512];
    uint32_t marker_lba;
    uint32_t reads;
} test_backend_t;

static int mock_read(block_device_t* dev, uint32_t lba, uint32_t count, void* data) {
    test_backend_t* backend = (test_backend_t*)dev->ctx;
    uint8_t* out = (uint8_t*)data;
    const uint8_t* source;
    uint32_t i;
    ++backend->reads;
    if (count != 1u) return FS_ERR_INVALID;
    if (lba == backend->marker_lba) source = backend->marker;
    else if (!lba) source = backend->boot;
    else return FS_ERR_INVALID;
    for (i = 0; i < 512u; ++i) out[i] = source[i];
    return FS_OK;
}

static int mock_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* data) {
    (void)dev;
    (void)lba;
    (void)count;
    (void)data;
    assert(!"swap discovery must not write");
    return FS_ERR_INVALID;
}

static void set_marker(test_backend_t* dev, unsigned pages) {
    static const char magic[] = "S1SWAP1";
    unsigned i;
    for (i = 0; i < sizeof(magic); ++i) dev->marker[i] = (uint8_t)magic[i];
    dev->marker[8] = (uint8_t)pages;
    dev->marker[9] = (uint8_t)(pages >> 8);
}

int main(void) {
    test_backend_t floppy = {{0}, {0}, 2366, 0};
    test_backend_t ata = {{0}, {0}, 0, 0};
    test_backend_t unrelated = {{0}, {0}, 0, 0};
    block_device_t floppy_dev = {512, 2880, &floppy, mock_read, mock_write};
    block_device_t ata_dev = {512, 2049, &ata, mock_read, mock_write};
    block_device_t unrelated_dev = {512, 4096, &unrelated, mock_read, mock_write};
    block_device_t* resolved = 0;
    uint32_t start = 0, pages = 0;
    floppy.boot[12] = 2;
    floppy.boot[19] = 0x3e;
    floppy.boot[20] = 0x09;
    floppy.boot[510] = 0x55;
    floppy.boot[511] = 0xaa;
    set_marker(&floppy, 64);
    set_marker(&ata, 256);
    block_core_set_root_device(&floppy_dev);
    assert(block_core_register_device("ata0", &ata_dev) == FS_OK);
    assert(block_core_register_device("ata1", &unrelated_dev) == FS_OK);
    assert(swap_storage_lookup("floppy", &resolved, &start, &pages) == 0);
    assert(resolved == &floppy_dev && start == 2367 && pages == 64);
    assert(swap_storage_visible_sectors(&floppy_dev) == 2366);
    assert(swap_storage_lookup("ata0", &resolved, &start, &pages) == 0);
    assert(resolved == block_core_find_device("ata0") && start == 1 && pages == 256);
    assert(swap_storage_lookup("ata1", &resolved, &start, &pages) == -POSIX_ENOENT);
    assert(swap_storage_lookup("ata2", &resolved, &start, &pages) == -POSIX_ENOENT);
    assert(unrelated.reads == 1u);
    set_marker(&ata, 257);
    assert(swap_storage_lookup("ata0", &resolved, &start, &pages) == -POSIX_EINVAL);
    return 0;
}
