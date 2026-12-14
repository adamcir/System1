#include "user_vm_core.h"
#include "mm_core.h"

#define PAGE_BYTES 4096u

typedef struct {
    sprg_image_t image;
    uint32_t node;
    unsigned refs;
} vm_image_t;

typedef struct {
    uint8_t* data;
    unsigned refs;
} vm_frame_t;

typedef struct vm_page {
    struct vm_page* next;
    uintptr_t addr;
    vm_frame_t* frame;
    unsigned flags;
} vm_page_t;

struct user_vm {
    paging_space_t space;
    vm_image_t* source;
    vm_page_t* pages;
};

static user_vm_t* create_space(vm_image_t* source) {
    user_vm_t* vm = kmalloc_core(sizeof(*vm));
    if (!vm) return 0;
    vm->space = paging_space_create();
    if (!vm->space) {
        kfree_core(vm);
        return 0;
    }
    vm->pages = 0;
    vm->source = source;
    ++source->refs;
    return vm;
}

user_vm_t* user_vm_create(const sprg_image_t* image, uint32_t node) {
    vm_image_t* source = kmalloc_core(sizeof(*source));
    user_vm_t* vm = 0;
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

static vm_frame_t* frame_create(void) {
    vm_frame_t* frame = kmalloc_core(sizeof(*frame));
    if (!frame) return 0;
    frame->data = mm_core_alloc_page();
    if (!frame->data) {
        kfree_core(frame);
        return 0;
    }
    frame->refs = 1u;
    return frame;
}

static void frame_release(vm_frame_t* frame) {
    if (--frame->refs) return;
    mm_core_free_page(frame->data);
    kfree_core(frame);
}

void user_vm_destroy(user_vm_t* vm) {
    if (!vm) return;
    paging_space_destroy(vm->space);
    while (vm->pages) {
        vm_page_t* page = vm->pages;
        vm->pages = page->next;
        frame_release(page->frame);
        kfree_core(page);
    }
    if (!--vm->source->refs) {
        sprg_core_close_image(vm->source->node);
        kfree_core(vm->source);
    }
    kfree_core(vm);
}

paging_space_t user_vm_space(const user_vm_t* vm) {
    return vm->space;
}

static int map_page(user_vm_t* vm, vm_page_t* page, unsigned flags) {
    return paging_space_map(vm->space, page->addr, (uintptr_t)page->frame->data, flags) == 0;
}

static int install_page(user_vm_t* vm, uintptr_t addr, vm_frame_t* frame,
                        unsigned flags, unsigned pte_flags) {
    vm_page_t* page = kmalloc_core(sizeof(*page));
    if (!page) return 0;
    page->addr = addr;
    page->frame = frame;
    page->flags = flags;
    if (!map_page(vm, page, pte_flags)) {
        kfree_core(page);
        return 0;
    }
    page->next = vm->pages;
    vm->pages = page;
    return 1;
}

user_vm_t* user_vm_clone(user_vm_t* vm) {
    user_vm_t* child = create_space(vm->source);
    if (!child) return 0;
    for (vm_page_t* page = vm->pages; page; page = page->next) {
        unsigned pte_flags = page->flags & ~PAGING_USER_WRITE;
        if (!install_page(child, page->addr, page->frame, page->flags, pte_flags)) {
            user_vm_destroy(child);
            return 0;
        }
        ++page->frame->refs;
        /* Its page table already exists. The parent stays protected on
         * partial clone failure and regains write access on first use. */
        map_page(vm, page, pte_flags);
    }
    return child;
}

static int prepare_resident(user_vm_t* vm, vm_page_t* page, unsigned access) {
    vm_frame_t* old = page->frame;
    if ((page->flags & access) != access) return 0;
    if (!(access & PAGING_USER_WRITE)) return 1;
    if (old->refs == 1u) return map_page(vm, page, page->flags);
    vm_frame_t* copy = frame_create();
    if (!copy) return 0;
    for (unsigned i = 0; i < PAGE_BYTES; ++i) copy->data[i] = old->data[i];
    page->frame = copy;
    if (!map_page(vm, page, page->flags)) {
        page->frame = old;
        frame_release(copy);
        return 0;
    }
    frame_release(old);
    return 1;
}

static int prepare_page(user_vm_t* vm, uintptr_t addr, unsigned access) {
    const sprg_image_t* image = &vm->source->image;
    unsigned flags = PAGING_USER_WRITE;
    uint32_t bytes = 0;
    uint64_t offset = 0;
    vm_frame_t* frame;
    for (vm_page_t* page = vm->pages; page; page = page->next)
        if (page->addr == addr) return prepare_resident(vm, page, access);
    if (addr < USER_VM_STACK_MIN) {
        const sprg_segment_t* seg = 0;
        for (unsigned i = 0; i < image->segment_count; ++i) {
            const sprg_segment_t* candidate = &image->segments[i];
            if (addr >= candidate->vaddr && addr - candidate->vaddr < candidate->memsz) {
                seg = candidate;
                break;
            }
        }
        if (!seg) return 0;
        flags = (seg->flags & SPRG_FLAG_W ? PAGING_USER_WRITE : 0u) |
                (seg->flags & SPRG_FLAG_X ? PAGING_USER_EXEC : 0u);
        uint64_t delta = addr - seg->vaddr;
        if (delta < seg->filesz) {
            uint64_t available = seg->filesz - delta;
            bytes = available < PAGE_BYTES ? (uint32_t)available : PAGE_BYTES;
            offset = seg->offset + delta;
        }
    }
    if ((flags & access) != access) return 0;
    frame = frame_create();
    if (!frame) return 0;
    for (unsigned i = 0; i < PAGE_BYTES; ++i) frame->data[i] = 0;
    if ((bytes && sprg_core_read_image(vm->source->node, offset, frame->data, bytes) != SPRG_OK) ||
        !install_page(vm, addr, frame, flags, flags)) {
        frame_release(frame);
        return 0;
    }
    return 1;
}

int user_vm_prepare(user_vm_t* vm, uintptr_t addr, uintptr_t size, unsigned access) {
    if (addr < USER_VM_BASE || addr >= USER_VM_STACK_TOP ||
        size > USER_VM_STACK_TOP - addr) return 0;
    if (!size) return 1;
    uintptr_t last = (addr + size - 1u) & ~(uintptr_t)(PAGE_BYTES - 1u);
    addr &= ~(uintptr_t)(PAGE_BYTES - 1u);
    for (;;) {
        if (!prepare_page(vm, addr, access)) return 0;
        if (addr == last) return 1;
        addr += PAGE_BYTES;
    }
}
