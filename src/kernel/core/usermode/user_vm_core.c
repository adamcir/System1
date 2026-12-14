#include "user_vm_core.h"
#include "mm_core.h"
#include "swap_core.h"
#include "posix_errno.h"

#define PAGE_BYTES 4096u
#define VM_RESERVE 10u

typedef struct {
    sprg_image_t image;
    uint32_t node;
    unsigned refs;
} vm_image_t;

typedef struct vm_frame {
    struct vm_frame* next;
    struct vm_frame* prev;
    uint8_t* data;
    uint32_t slot;
    unsigned refs, pins, dirty;
} vm_frame_t;

typedef struct vm_page {
    struct vm_page* next;
    uintptr_t addr;
    vm_frame_t* frame;
    unsigned flags;
    unsigned pinned;
} vm_page_t;

struct user_vm {
    paging_space_t space;
    vm_image_t* source;
    vm_page_t* pages;
    struct user_vm* next;
    unsigned syscall_depth;
};
static user_vm_t* spaces;
static vm_frame_t* first_frame;
static vm_frame_t* last_frame;

/* IRQ-serialized on the single CPU. Kernel memory and page tables are
 * never pageable. Writable mappings conservatively mark data dirty. */
static void frame_unlink(vm_frame_t* f) {
    if (f->prev) f->prev->next = f->next; else first_frame = f->next;
    if (f->next) f->next->prev = f->prev; else last_frame = f->prev;
}
static void frame_append(vm_frame_t* f) {
    f->prev = last_frame;
    f->next = 0;
    if (last_frame) last_frame->next = f; else first_frame = f;
    last_frame = f;
}
static void frame_touch(vm_frame_t* f) {
    if (last_frame != f) { frame_unlink(f); frame_append(f); }
}
static int reclaim_one(const vm_frame_t* exclude) {
    for (vm_frame_t* f = first_frame; f; f = f->next) {
        uint32_t slot = 0;
        if (!f->data || f->pins || f == exclude) continue;
        if (f->dirty && swap_alloc_write(f->data, &slot) < 0) continue;
        /* Invalidate every COW alias before releasing the physical frame. */
        for (user_vm_t* vm = spaces; vm; vm = vm->next)
            for (vm_page_t* p = vm->pages; p; p = p->next)
                if (p->frame == f) paging_space_unmap(vm->space, p->addr);
        mm_core_free_page(f->data);
        f->data = 0;
        f->slot = slot;
        return 1;
    }
    return 0;
}
static void reserve_pages(unsigned count, const vm_frame_t* exclude) {
    mm_stats_t st;
    mm_core_get_stats(&st);
    while (st.free_pages < count && reclaim_one(exclude))
        mm_core_get_stats(&st);
}
void user_vm_reserve(unsigned count) { reserve_pages(count, 0); }

static user_vm_t* create_space(vm_image_t* source) {
    user_vm_t* vm;
    reserve_pages(VM_RESERVE, 0);
    vm = kmalloc_core(sizeof(*vm));
    if (!vm) return 0;
    vm->space = paging_space_create();
    if (!vm->space) { kfree_core(vm); return 0; }
    vm->pages = 0;
    vm->source = source;
    vm->syscall_depth = 0;
    vm->next = spaces;
    spaces = vm;
    ++source->refs;
    return vm;
}
user_vm_t* user_vm_create(const sprg_image_t* image, uint32_t node) {
    vm_image_t* source;
    user_vm_t* vm = 0;
    reserve_pages(VM_RESERVE, 0);
    source = kmalloc_core(sizeof(*source));
    if (source) {
        source->image = *image;
        source->node = node;
        source->refs = 0;
        vm = create_space(source);
        if (!vm) kfree_core(source);
    }
    if (!vm) sprg_core_close_image(node);
    return vm;
}
static uint8_t* allocate_data(const vm_frame_t* exclude) {
    uint8_t* data;
    reserve_pages(VM_RESERVE, exclude);
    data = mm_core_alloc_page();
    while (!data && reclaim_one(exclude)) data = mm_core_alloc_page();
    return data;
}
static vm_frame_t* frame_create(const vm_frame_t* exclude) {
    vm_frame_t* f;
    reserve_pages(VM_RESERVE, exclude);
    f = kmalloc_core(sizeof(*f));
    if (!f) return 0;
    f->data = allocate_data(exclude);
    if (!f->data) { kfree_core(f); return 0; }
    f->refs = 1u; f->pins = 0; f->dirty = 0; f->slot = 0;
    frame_append(f);
    return f;
}
static void frame_release(vm_frame_t* f) {
    if (--f->refs) return;
    if (f->data) mm_core_free_page(f->data);
    if (f->slot) swap_free(f->slot);
    frame_unlink(f);
    kfree_core(f);
}
void user_vm_begin_syscall(user_vm_t* vm) { if (vm) ++vm->syscall_depth; }
void user_vm_end_syscall(user_vm_t* vm) {
    if (!vm || !vm->syscall_depth || --vm->syscall_depth) return;
    for (vm_page_t* p = vm->pages; p; p = p->next)
        if (p->pinned) { --p->frame->pins; p->pinned = 0; }
}
void user_vm_destroy(user_vm_t* vm) {
    user_vm_t** link = &spaces;
    if (!vm) return;
    while (*link && *link != vm) link = &(*link)->next;
    if (*link) *link = vm->next;
    paging_space_destroy(vm->space);
    while (vm->pages) {
        vm_page_t* p = vm->pages;
        vm->pages = p->next;
        if (p->pinned) --p->frame->pins;
        frame_release(p->frame);
        kfree_core(p);
    }
    if (!--vm->source->refs) {
        sprg_core_close_image(vm->source->node);
        kfree_core(vm->source);
    }
    kfree_core(vm);
}
paging_space_t user_vm_space(const user_vm_t* vm) { return vm->space; }
static int map_page(user_vm_t* vm, vm_page_t* p, unsigned flags) {
    if (!p->frame->data) return 0;
    if (paging_space_map(vm->space, p->addr, (uintptr_t)p->frame->data, flags) != 0)
        return 0;
    if (flags & PAGING_USER_WRITE) p->frame->dirty = 1;
    return 1;
}
static int install_page(user_vm_t* vm, uintptr_t addr, vm_frame_t* f,
                        unsigned flags, unsigned pte_flags) {
    vm_page_t* p = kmalloc_core(sizeof(*p));
    if (!p) return 0;
    p->addr = addr; p->frame = f; p->flags = flags; p->pinned = 0;
    if (f->data && !map_page(vm, p, pte_flags)) { kfree_core(p); return 0; }
    p->next = vm->pages; vm->pages = p;
    return 1;
}
user_vm_t* user_vm_clone(user_vm_t* vm) {
    user_vm_t* child = create_space(vm->source);
    if (!child) return 0;
    for (vm_page_t* p = vm->pages; p; p = p->next) {
        unsigned flags = p->flags & ~PAGING_USER_WRITE;
        reserve_pages(VM_RESERVE, p->frame);
        if (!install_page(child, p->addr, p->frame, p->flags, flags)) {
            user_vm_destroy(child); return 0;
        }
        ++p->frame->refs;
        if (p->frame->data) (void)map_page(vm, p, flags);
    }
    return child;
}

/* Source executable stays pinned for the VM lifetime. */
static int page_source(user_vm_t* vm, uintptr_t addr, unsigned* flags,
                       uint64_t* offset, uint32_t* bytes) {
    const sprg_image_t* image = &vm->source->image;
    *flags = PAGING_USER_WRITE; *offset = 0; *bytes = 0;
    if (addr >= USER_VM_STACK_MIN) return 1;
    for (unsigned i = 0; i < image->segment_count; ++i) {
        const sprg_segment_t* seg = &image->segments[i];
        uint64_t delta;
        if (addr < seg->vaddr || addr - seg->vaddr >= seg->memsz) continue;
        delta = addr - seg->vaddr;
        *flags = (seg->flags & SPRG_FLAG_W ? PAGING_USER_WRITE : 0u) |
                 (seg->flags & SPRG_FLAG_X ? PAGING_USER_EXEC : 0u);
        if (delta < seg->filesz) {
            uint64_t available = seg->filesz - delta;
            *bytes = available < PAGE_BYTES ? (uint32_t)available : PAGE_BYTES;
            *offset = seg->offset + delta;
        }
        return 1;
    }
    return 0;
}
static int fill_source(user_vm_t* vm, uintptr_t addr, uint8_t* data) {
    unsigned flags;
    uint32_t bytes;
    uint64_t offset;
    if (!page_source(vm, addr, &flags, &offset, &bytes)) return 0;
    for (unsigned i = 0; i < PAGE_BYTES; ++i) data[i] = 0;
    return !bytes || sprg_core_read_image(vm->source->node, offset, data, bytes) == SPRG_OK;
}
static int restore_frame(user_vm_t* vm, vm_page_t* p) {
    vm_frame_t* f = p->frame;
    uint8_t* data;
    if (f->data) return 1;
    data = allocate_data(f);
    if (!data) return 0;
    if (f->slot ? swap_read(f->slot, data) < 0 : !fill_source(vm, p->addr, data)) {
        mm_core_free_page(data); return 0;
    }
    if (f->slot) swap_free(f->slot);
    f->slot = 0; f->data = data;
    frame_touch(f);
    return 1;
}
static int prepare_resident(user_vm_t* vm, vm_page_t* p, unsigned access) {
    vm_frame_t* old = p->frame;
    unsigned flags = p->flags & ~PAGING_USER_WRITE;
    if ((p->flags & access) != access || !restore_frame(vm, p)) return 0;
    if (!(access & PAGING_USER_WRITE)) {
        if (old->refs == 1u && old->dirty) flags = p->flags;
        return map_page(vm, p, flags);
    }
    if (old->refs == 1u) return map_page(vm, p, p->flags);
    vm_frame_t* copy = frame_create(old);
    if (!copy) return 0;
    for (unsigned i = 0; i < PAGE_BYTES; ++i) copy->data[i] = old->data[i];
    p->frame = copy;
    if (!map_page(vm, p, p->flags)) {
        p->frame = old; frame_release(copy); return 0;
    }
    if (p->pinned) { --old->pins; ++copy->pins; }
    frame_release(old);
    return 1;
}
static int prepare_page(user_vm_t* vm, uintptr_t addr, unsigned access) {
    unsigned flags;
    uint32_t bytes;
    uint64_t offset;
    vm_frame_t* f;
    vm_page_t* p;
    for (p = vm->pages; p; p = p->next)
        if (p->addr == addr) {
            if (!prepare_resident(vm, p, access)) return 0;
            goto ready;
        }
    if (!page_source(vm, addr, &flags, &offset, &bytes) || (flags & access) != access)
        return 0;
    f = frame_create(0);
    if (!f) return 0;
    if (!fill_source(vm, addr, f->data) ||
        !install_page(vm, addr, f, flags,
                      access & PAGING_USER_WRITE ? flags : flags & ~PAGING_USER_WRITE)) {
        frame_release(f); return 0;
    }
    p = vm->pages;
ready:
    if (vm->syscall_depth && !p->pinned) { p->pinned = 1; ++p->frame->pins; }
    frame_touch(p->frame);
    return 1;
}
int user_vm_prepare(user_vm_t* vm, uintptr_t addr, uintptr_t size, unsigned access) {
    uintptr_t last;
    if (addr < USER_VM_BASE || addr >= USER_VM_STACK_TOP ||
        size > USER_VM_STACK_TOP - addr) return 0;
    if (!size) return 1;
    last = (addr + size - 1u) & ~(uintptr_t)(PAGE_BYTES - 1u);
    addr &= ~(uintptr_t)(PAGE_BYTES - 1u);
    for (;;) {
        if (!prepare_page(vm, addr, access)) return 0;
        if (addr == last) return 1;
        addr += PAGE_BYTES;
    }
}
/* Shared COW aliases reference the same slot through their frame.
 * Never recursively reclaim during draining. Keep the old slot on error. */
int user_vm_move_swap(uint32_t old_slot, uint32_t new_slot, const void* incoming) {
    for (vm_frame_t* f = first_frame; f; f = f->next) {
        if (f->slot != old_slot) continue;
        if (new_slot) { f->slot = new_slot; return 0; }
        uint8_t* data = mm_core_alloc_page();
        if (!data) return -POSIX_ENOSPC;
        for (unsigned i = 0; i < PAGE_BYTES; ++i)
            data[i] = ((const uint8_t*)incoming)[i];
        f->data = data; f->slot = 0;
        frame_touch(f);
        return 0;
    }
    return -POSIX_EINVAL;
}
