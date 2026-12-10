#ifndef SYSTEM_MODULE_H
#define SYSTEM_MODULE_H
#include "types.h"
#include "smod.h"

/* Load compatible modules from the mounted /boot/modules directory.
 * Absent directory and invalid modules do not prevent boot.
 */
int smod_boot_load_all(uint32_t boot_magic);
/* Bootloader/embedded SMOD activation before MM, IRQ and filesystem init. */
int smod_boot_early_init(uint32_t magic, uint32_t info_ptr);

/* Kernel core consumers; backed by resident hardware SMOD drivers. */
void smod_serial_write(char value);
int smod_serial_available(void);
int smod_serial_rx_available(void);
int smod_serial_read(void);
int smod_rtc_read(smod_clock_time_t* time);
uint32_t smod_module_count(void);
const char* smod_module_name(uint32_t index);

#endif
