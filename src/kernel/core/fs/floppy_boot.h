#ifndef SYSTEM1_FLOPPY_BOOT_H
#define SYSTEM1_FLOPPY_BOOT_H
#include "types.h"

/* Stable SLB floppy handoff layout. Cache is optional; the full physical
 * floppy span is reserved even if the cached FAT volume is shorter. */
#define FLOPPY_BOOT_MAGIC 0x53314D47u
#define FLOPPY_CACHE_BASE 0x00100000u
#define FLOPPY_CACHE_BYTES (2880u * 512u)
#define FLOPPY_CACHE_MIN_KIB 6144u
#define FLOPPY_IDENTITY_LIMIT 0x01000000u
typedef struct {
    uint32_t boot_drive;
    uint32_t kernel_load_addr;
    uint32_t kernel_size_bytes;
    uint32_t boot_sector_addr;
    uint32_t fat_addr;
    uint32_t root_dir_addr;
    uint32_t fat_lba;
    uint32_t fat_sectors;
    uint32_t root_lba;
    uint32_t root_sectors;
    uint32_t floppy_image_addr;
    uint32_t extended_kib;
} floppy_boot_info_t;
#endif
