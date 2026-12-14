#ifndef SYSTEM1_COMMON_PAGING_CORE_H
#define SYSTEM1_COMMON_PAGING_CORE_H

#include "types.h"

int paging_core_init(uint32_t boot_magic, uint32_t boot_info_ptr);
uint8_t paging_core_is_enabled(void);
uintptr_t paging_core_identity_limit(void);
void paging_core_handle_page_fault(void);
int paging_core_set_user_range(uintptr_t start, uintptr_t end, uint8_t writable);

typedef uintptr_t paging_space_t;
#define PAGING_USER_WRITE 1u
#define PAGING_USER_EXEC  2u
paging_space_t paging_space_create(void);
void paging_space_destroy(paging_space_t space);
void paging_space_select(paging_space_t space);
int paging_space_map(paging_space_t space, uintptr_t addr, uintptr_t phys, unsigned flags);
void paging_space_unmap(paging_space_t space, uintptr_t addr);
uintptr_t paging_fault_address(void);

#endif
