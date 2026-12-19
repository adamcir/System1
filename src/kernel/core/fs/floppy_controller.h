#ifndef SYSTEM_FLOPPY_CONTROLLER_H
#define SYSTEM_FLOPPY_CONTROLLER_H

#include "types.h"

/* Hardware-neutral floppy controller callbacks.
 * Filesystems see only block devices; only the PC driver touches DMA/FDC.
 */
#define SYSTEM_FLOPPY_ABI 2u
#define SYSTEM_FLOPPY_PREVIOUS_ABI 1u

typedef struct system_floppy_controller_ops {
    uint32_t abi_version;
    int (*read_sector)(void* buffer, uint32_t lba);
    int (*write_sector)(const void* buffer, uint32_t lba);
    void (*reset_state)(void);
    int (*read_drive)(unsigned drive, void* buffer, uint32_t lba);
    int (*write_drive)(unsigned drive, const void* buffer, uint32_t lba);
    unsigned (*drive_mask)(void);
} system_floppy_controller_ops_t;

int floppy_controller_register(const system_floppy_controller_ops_t* ops);
int floppy_controller_read_sector(void* buffer, uint32_t lba);
int floppy_controller_write_sector(const void* buffer, uint32_t lba);
int floppy_controller_read_drive(unsigned drive, void* buffer, uint32_t lba);
int floppy_controller_write_drive(unsigned drive, const void* buffer, uint32_t lba);
void floppy_controller_reset(void);
void floppy_controller_tick(void);

/* Boot-only PC adapter, registered by the i386-floppy platform entry. */
void floppy_controller_platform_init(void);

#endif
