#include "floppy_controller.h"
#include "fs_core.h"
#include "block_core.h"
#include "klog.h"

static const system_floppy_controller_ops_t* controller;
/* ISA DMA must not cross a 64 KiB boundary or reach transient user memory. */
static uint8_t dma_sector[512] __attribute__((aligned(512)));
/* 100 Hz kernel timer. Reset state shuts off motor after two seconds idle.
 * The transfer guard prevents IRQ0 from stopping an active controller. */
#define FLOPPY_IDLE_TICKS 200u
static volatile unsigned idle_ticks;
static volatile uint8_t transfer_active;

int floppy_controller_read_drive(unsigned drive, void* buffer, uint32_t lba) {
    if (!controller || !buffer || drive > 1u || lba >= 2880u ||
        (drive && controller->abi_version != SYSTEM_FLOPPY_ABI)) return FS_ERR_INVALID;
    if (transfer_active) return FS_ERR_BUSY;
    transfer_active = 1u;
    int rc = drive ? controller->read_drive(drive, dma_sector, lba) :
                     controller->read_sector(dma_sector, lba);
    if (rc == FS_OK) {
        for (unsigned i = 0; i < 512u; ++i) ((uint8_t*)buffer)[i] = dma_sector[i];
        idle_ticks = FLOPPY_IDLE_TICKS;
    } else {
        controller->reset_state();
        idle_ticks = 0u;
    }
    transfer_active = 0u;
    if (rc != FS_OK) {
        klog_status("fdc", "Sector read failed, LBA", (int)lba);
        klog_status("fdc", "Controller FS status", rc);
    }
    return rc;
}
int floppy_controller_write_drive(unsigned drive, const void* buffer, uint32_t lba) {
    if (!controller || !buffer || drive > 1u || lba >= 2880u ||
        (drive && controller->abi_version != SYSTEM_FLOPPY_ABI)) return FS_ERR_INVALID;
    if (transfer_active) return FS_ERR_BUSY;
    transfer_active = 1u;
    for (unsigned i = 0; i < 512u; ++i) dma_sector[i] = ((const uint8_t*)buffer)[i];
    int rc = drive ? controller->write_drive(drive, dma_sector, lba) :
                     controller->write_sector(dma_sector, lba);
    if (rc == FS_OK) idle_ticks = FLOPPY_IDLE_TICKS;
    else {
        controller->reset_state();
        idle_ticks = 0u;
    }
    transfer_active = 0u;
    if (rc != FS_OK) {
        klog_status("fdc", "Sector write failed, LBA", (int)lba);
        klog_status("fdc", "Controller FS status", rc);
    }
    return rc;
}
int floppy_controller_read_sector(void* buffer, uint32_t lba) {
    return floppy_controller_read_drive(0u, buffer, lba);
}
int floppy_controller_write_sector(const void* buffer, uint32_t lba) {
    return floppy_controller_write_drive(0u, buffer, lba);
}

static int floppy_block_read(block_device_t* dev, uint32_t lba, uint32_t count, void* buf) {
    unsigned drive = (unsigned)(uintptr_t)dev->ctx;
    for (uint32_t i = 0; i < count; ++i) {
        int rc = floppy_controller_read_drive(drive, (uint8_t*)buf + i*512u, lba+i);
        if (rc != FS_OK) return rc;
    }
    return FS_OK;
}
static int floppy_block_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* buf) {
    unsigned drive = (unsigned)(uintptr_t)dev->ctx;
    for (uint32_t i = 0; i < count; ++i) {
        int rc = floppy_controller_write_drive(drive, (const uint8_t*)buf + i*512u, lba+i);
        if (rc != FS_OK) return rc;
    }
    return FS_OK;
}

int floppy_controller_register(const system_floppy_controller_ops_t* ops) {
    if (!ops || (ops->abi_version != SYSTEM_FLOPPY_ABI && ops->abi_version != SYSTEM_FLOPPY_PREVIOUS_ABI) ||
        !ops->read_sector || !ops->write_sector || !ops->reset_state ||
        (ops->abi_version == SYSTEM_FLOPPY_ABI &&
         (!ops->read_drive || !ops->write_drive || !ops->drive_mask))) {
        return FS_ERR_INVALID;
    }
    controller = ops;
    unsigned mask = ops->abi_version == SYSTEM_FLOPPY_ABI ? ops->drive_mask() : 1u;
    for (unsigned drive = 0; drive < 2u; ++drive) {
        char name[] = "fd0";
        name[2] += drive;
        if ((mask & (1u << drive)) && !block_core_find_device(name)) {
            block_device_t d = {512u,2880u,(void*)(uintptr_t)drive,floppy_block_read,floppy_block_write};
            (void)block_core_register_device(name, &d);
        }
    }
    return FS_OK;
}

void floppy_controller_reset(void) {
    if (controller && !transfer_active) {
        idle_ticks = 0u;
        controller->reset_state();
    }
}

void floppy_controller_tick(void) {
    if (controller && !transfer_active && idle_ticks && --idle_ticks == 0u)
        controller->reset_state();
}
