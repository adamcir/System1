#include "smod.h"
#include "block_core.h"

/* PC legacy ATA channels in compatibility mode. Each command transfers one
 * sector in PIO mode, with polling and bounded timeouts. */
#define ATA_DRIVE_HEAD 6u
#define ATA_STATUS 7u
#define ATA_COMMAND 7u
#define ATA_BUSY 0x80u
#define ATA_DRQ 0x08u
#define ATA_ERROR 0x21u
#define ATA_LBA28_SECTORS 0x10000000u
#define ATA_TIMEOUT 200000u

typedef struct {
    uint16_t base;
    uint16_t control;
    uint8_t slave;
} ata_drive_t;

static ata_drive_t drives[4];

static uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1,%0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint16_t inw(uint16_t port) {
    uint16_t value;
    __asm__ volatile ("inw %1,%0" : "=a"(value) : "Nd"(port));
    return value;
}

static void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0,%1" :: "a"(value), "Nd"(port));
}

static void outw(uint16_t port, uint16_t value) {
    __asm__ volatile ("outw %0,%1" :: "a"(value), "Nd"(port));
}

static void ata_delay(ata_drive_t* drive) {
    uint32_t i;
    for (i = 0; i < 4; ++i) (void)inb(drive->control);
}

static int ata_wait(ata_drive_t* drive, uint8_t expect_drq) {
    uint32_t i;
    for (i = 0; i < ATA_TIMEOUT; ++i) {
        uint8_t status = inb(drive->control);
        if (status == 0xffu) return FS_ERR_INVALID;
        if (!status || (status & ATA_BUSY)) continue;
        if (status & ATA_ERROR) return FS_ERR_INVALID;
        if (!!(status & ATA_DRQ) == expect_drq) return FS_OK;
    }
    return FS_ERR_INVALID;
}

static uint32_t ata_capacity(ata_drive_t* drive) {
    uint32_t i;
    uint32_t sectors = 0;
    uint16_t capabilities = 0;
    uint16_t sector_info = 0;
    if (inb(drive->control) == 0xffu) return 0;
    outb(drive->control, 2u); /* nIEN: synchronous polling. */
    outb(drive->base + ATA_DRIVE_HEAD, (uint8_t)(0xa0u | drive->slave << 4));
    ata_delay(drive);
    outb(drive->base + 2u, 0u);
    outb(drive->base + 3u, 0u);
    outb(drive->base + 4u, 0u);
    outb(drive->base + 5u, 0u);
    outb(drive->base + ATA_COMMAND, 0xecu); /* IDENTIFY DEVICE */
    ata_delay(drive);
    if (!inb(drive->base + ATA_STATUS) || ata_wait(drive, 1u) != FS_OK)
        return 0;
    for (i = 0; i < 256u; ++i) {
        uint16_t value = inw(drive->base);
        if (i == 49u) capabilities = value;
        if (i == 60u) sectors = value;
        if (i == 61u) sectors |= (uint32_t)value << 16;
        if (i == 106u) sector_info = value;
    }
    if (!(capabilities & (1u << 9))) return 0;
    if ((sector_info & 0xd000u) == 0x5000u) return 0; /* Logical sectors exceed 512 bytes. */
    return sectors > ATA_LBA28_SECTORS ? ATA_LBA28_SECTORS : sectors;
}

static int ata_transfer(block_device_t* dev, uint32_t lba, uint32_t count,
                        void* read_buffer, const void* write_buffer) {
    ata_drive_t* drive = (ata_drive_t*)dev->ctx;
    uint8_t* in = (uint8_t*)read_buffer;
    const uint8_t* out = (const uint8_t*)write_buffer;
    uint32_t i;
    if (!count || lba >= dev->sector_count || count > dev->sector_count - lba)
        return FS_ERR_INVALID;
    for (i = 0; i < count; ++i, ++lba) {
        uint32_t j;
        outb(drive->base + ATA_DRIVE_HEAD,
             (uint8_t)(0xe0u | drive->slave << 4 | (lba >> 24)));
        ata_delay(drive);
        if (ata_wait(drive, 0u) != FS_OK) return FS_ERR_INVALID;
        outb(drive->base + 2u, 1u);
        outb(drive->base + 3u, (uint8_t)lba);
        outb(drive->base + 4u, (uint8_t)(lba >> 8));
        outb(drive->base + 5u, (uint8_t)(lba >> 16));
        outb(drive->base + ATA_COMMAND, out ? 0x30u : 0x20u);
        ata_delay(drive);
        if (ata_wait(drive, 1u) != FS_OK) return FS_ERR_INVALID;
        for (j = 0; j < 256u; ++j) {
            if (out) {
                outw(drive->base, (uint16_t)out[0] | (uint16_t)out[1] << 8);
                out += 2;
            } else {
                uint16_t value = inw(drive->base);
                *in++ = (uint8_t)value;
                *in++ = (uint8_t)(value >> 8);
            }
        }
        ata_delay(drive);
        if (ata_wait(drive, 0u) != FS_OK) return FS_ERR_INVALID;
    }
    if (out) {
        outb(drive->base + ATA_COMMAND, 0xe7u); /* FLUSH CACHE */
        ata_delay(drive);
        if (ata_wait(drive, 0u) != FS_OK) return FS_ERR_INVALID;
    }
    return FS_OK;
}

static int ata_read(block_device_t* dev, uint32_t lba, uint32_t count, void* data) {
    return ata_transfer(dev, lba, count, data, 0);
}

static int ata_write(block_device_t* dev, uint32_t lba, uint32_t count, const void* data) {
    return ata_transfer(dev, lba, count, 0, data);
}

__attribute__((section(".text.smod_entry")))
int smod_entry(const smod_api_v3_t* api) {
    uint32_t i;
    uint32_t found = 0;
    char name[] = "ata0";
    if (!api || api->abi_version != SMOD_API_VERSION || !api->register_block) return -1;
    for (i = 0; i < 4u; ++i) {
        block_device_t dev;
        drives[i].base = i < 2u ? 0x1f0u : 0x170u;
        drives[i].control = i < 2u ? 0x3f6u : 0x376u;
        drives[i].slave = (uint8_t)(i & 1u);
        dev.sector_count = ata_capacity(&drives[i]);
        if (!dev.sector_count) continue;
        dev.sector_size = 512u;
        dev.ctx = &drives[i];
        dev.read = ata_read;
        dev.write = ata_write;
        name[3] = (char)('0' + i);
        if (api->register_block(name, &dev) != 0) return -1;
        ++found;
    }
    return found ? 0 : -1;
}
