#include <assert.h>
#include "floppy_controller.h"
#include "block_core.h"
static unsigned resets, reads, writes;
static int fail;
static void reset(void) { ++resets; }
static unsigned mask(void) { return 3u; }
static int read_drive(unsigned drive, void* buffer, uint32_t lba) {
    assert(drive <= 1u && lba < 2880u);
    assert(((uintptr_t)buffer & 511u) == 0u);
    unsigned before = resets;
    /* IRQ0 may run while controller/DMA is active; it must not reset it. */
    for (unsigned i = 0; i < 300u; ++i) floppy_controller_tick();
    assert(resets == before);
    ((uint8_t*)buffer)[0] = 0x5a;
    ++reads;
    return fail ? FS_ERR_INVALID : FS_OK;
}
static int write_drive(unsigned drive, const void* buffer, uint32_t lba) {
    assert(drive == 1u && lba == 10u && ((const uint8_t*)buffer)[0] == 0x5a);
    ++writes;
    return FS_OK;
}
static int read0(void* buffer, uint32_t lba) { return read_drive(0, buffer, lba); }
static int write0(const void* buffer, uint32_t lba) { (void)buffer; (void)lba; return FS_OK; }
void klog_status(const char* prefix, const char* text, int code) { (void)prefix; (void)text; (void)code; }
int main(void) {
    const system_floppy_controller_ops_t ops = {
        SYSTEM_FLOPPY_ABI, read0, write0, reset, read_drive, write_drive, mask
    };
    uint8_t data[512] = {0};
    assert(floppy_controller_register(&ops) == FS_OK);
    assert(block_core_find_device("fd0") && block_core_find_device("fd1"));
    assert(floppy_controller_read_sector(data, 12) == FS_OK && data[0] == 0x5a);
    for (unsigned i = 0; i < 199; ++i) floppy_controller_tick();
    assert(resets == 0);
    assert(floppy_controller_write_drive(1, data, 10) == FS_OK);
    for (unsigned i = 0; i < 199; ++i) floppy_controller_tick();
    assert(resets == 0);
    floppy_controller_tick();
    assert(resets == 1);
    for (unsigned i = 0; i < 300; ++i) floppy_controller_tick();
    assert(resets == 1);
    fail = 1;
    assert(floppy_controller_read_drive(1, data, 25) == FS_ERR_INVALID);
    assert(resets == 2 && reads == 2 && writes == 1);
    for (unsigned i = 0; i < 300; ++i) floppy_controller_tick();
    assert(resets == 2);
    return 0;
}
