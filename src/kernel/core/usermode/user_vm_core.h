#ifndef SYSTEM1_USER_VM_CORE_H
#define SYSTEM1_USER_VM_CORE_H

#include "paging_core.h"
#include "sprg_core.h"

#define USER_VM_BASE 0x40000000u
#define USER_VM_STACK_TOP 0xc0000000u
#define USER_VM_STACK_MIN (USER_VM_STACK_TOP - 0x10000u)
#define USER_VM_IMAGE_END (USER_VM_STACK_MIN - 4096u)

typedef struct user_vm user_vm_t;

/* VM operations run with interrupts disabled. Creation consumes the image pin. */
user_vm_t* user_vm_create(const sprg_image_t* image, uint32_t node);
void user_vm_destroy(user_vm_t* vm);
user_vm_t* user_vm_clone(user_vm_t* vm);
paging_space_t user_vm_space(const user_vm_t* vm);
void user_vm_begin_syscall(user_vm_t* vm);
void user_vm_end_syscall(user_vm_t* vm);
void user_vm_reserve(unsigned count);
int user_vm_move_swap(uint32_t old_slot, uint32_t new_slot, const void* incoming);
int user_vm_prepare(user_vm_t* vm, uintptr_t addr, uintptr_t size, unsigned access);

#endif
