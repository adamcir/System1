#include "floppy_controller.h"
#include "fs_core.h"
#include "block_core.h"

/* Common sector-device adapter. No I/O ports or PC-specific DMA here. */
static const system_floppy_controller_ops_t* controller;
/* ISA DMA must not cross a 64 KiB boundary. A 512-byte aligned buffer
 * also keeps DMA out of user buffers and transient kernel stacks. */
static uint8_t dma_sector[512] __attribute__((aligned(512)));

static int floppy_block_read(block_device_t* dev, uint32_t lba, uint32_t count, void* buf) {
    (void)dev;
    for (uint32_t i = 0; i < count; ++i)
        if (floppy_controller_read_sector((uint8_t*)buf + i*512u,lba+i) != FS_OK)
            return FS_ERR_INVALID;
    return FS_OK;
}
static int floppy_block_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* buf) {
    (void)dev;
    for (uint32_t i = 0; i < count; ++i)
        if (floppy_controller_write_sector((const uint8_t*)buf + i*512u,lba+i) != FS_OK)
            return FS_ERR_INVALID;
    return FS_OK;
}

int floppy_controller_register(const system_floppy_controller_ops_t* ops) {
    if (!ops || ops->abi_version != SYSTEM_FLOPPY_ABI ||
        !ops->read_sector || !ops->write_sector || !ops->reset_state) {
        return FS_ERR_INVALID;
    }
    controller = ops;
    if (!block_core_find_device("fd0")) {
        block_device_t d = {512u,2880u,0,floppy_block_read,floppy_block_write};
        (void)block_core_register_device("fd0", &d);
    }
    return FS_OK;
}

int floppy_controller_read_sector(void* buffer, uint32_t lba) {
    if (!controller || !buffer || lba >= 2880u) return FS_ERR_INVALID;
    {
        uint32_t i;
        int rc = controller->read_sector(dma_sector, lba);
        if (rc != FS_OK) return rc;
        for (i = 0u; i < 512u; ++i) ((uint8_t*)buffer)[i] = dma_sector[i];
        return FS_OK;
    }
}

int floppy_controller_write_sector(const void* buffer, uint32_t lba) {
    if (!controller || !buffer || lba >= 2880u) return FS_ERR_INVALID;
    {
        uint32_t i;
        for (i = 0u; i < 512u; ++i) dma_sector[i] = ((const uint8_t*)buffer)[i];
        return controller->write_sector(dma_sector, lba);
    }
}

void floppy_controller_reset(void) {
    if (controller) controller->reset_state();
}
