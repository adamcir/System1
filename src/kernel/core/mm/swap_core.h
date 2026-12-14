#ifndef SYSTEM1_SWAP_CORE_H
#define SYSTEM1_SWAP_CORE_H

#include "types.h"
#define SYSTEM1_SWAP_KERNEL
#include "system1/swap.h"
#undef SYSTEM1_SWAP_KERNEL

#define SWAP_PAGE_BYTES 4096u

/*
 * Serialize calls on the single CPU with interrupts disabled. Backing
 * devices must use resident buffers and complete I/O synchronously.
 * A slot belongs to one VM page, which may have multiple VM references.
 */
int swap_enable_area(const char* name);
int swap_list_areas(system1_swap_info_t* out, unsigned cap);
int swap_area_stats(const char* name, uint32_t* total, uint32_t* used);
int swap_alloc_write(const void* aligned_page, uint32_t* slot);
int swap_read(uint32_t slot, void* aligned_page);
void swap_free(uint32_t slot);

/*
 * The callback must update all references to old_slot on success. A zero
 * new_slot means the callback must restore the page to RAM from incoming_page.
 * On failure leave the old references intact. The manager retires the old
 * slot or releases the replacement. Do not retain incoming_page.
 */
typedef int (*swap_move_page_t)(uint32_t old_slot, uint32_t new_slot,
                                const void* incoming_page);
int swap_disable_area(const char* name, swap_move_page_t move);
int swap_redirect_area(const char* source, const char* target, swap_move_page_t move);

#endif
