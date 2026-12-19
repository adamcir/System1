/* x86-specific paging tables, CR0/CR2/CR3 and TLB handling.
 * Kept in the x86 architecture layer instead of the portable kernel core.
 * Required before filesystem and native SMOD loading; built into the kernel.
 */
#include "paging_core.h"
#include "klog.h"
#include "tty.h"
#include "floppy_boot.h"

#define MB2_BOOTLOADER_MAGIC 0x36D76289u
#define FLOPPY_MAGIC 0x53314D47u

#define PAGE_SIZE 4096u
#if defined(SYSTEM1_FLOPPY_BOOT)
#define PAGING_IDENTITY_LIMIT FLOPPY_IDENTITY_LIMIT
#define X86_PT_COUNT (FLOPPY_IDENTITY_LIMIT / 0x00400000u)
#else
#define PAGING_IDENTITY_LIMIT 0x04000000u
#define X86_PT_COUNT 16u
#endif

typedef struct {
    uint32_t total_size;
    uint32_t reserved;
} mb2_info_t;

typedef struct {
    uint32_t type;
    uint32_t size;
} mb2_tag_t;

typedef struct {
    uint32_t type;
    uint32_t size;
    uint32_t entry_size;
    uint32_t entry_version;
} mb2_mmap_tag_t;

typedef struct {
    uint64_t addr;
    uint64_t len;
    uint32_t type;
    uint32_t zero;
} mb2_mmap_entry_t;

static uint8_t g_paging_enabled = 0;

#if defined(__x86_64__)
static uint64_t g_pml4[512] __attribute__((aligned(PAGE_SIZE)));
static uint64_t g_pdpt[512] __attribute__((aligned(PAGE_SIZE)));
static uint64_t g_pd[512] __attribute__((aligned(PAGE_SIZE)));
static uint64_t g_pt[32][512] __attribute__((aligned(PAGE_SIZE)));
#else
static uint32_t g_pd[1024] __attribute__((aligned(PAGE_SIZE)));
static uint32_t g_pt[X86_PT_COUNT][1024] __attribute__((aligned(PAGE_SIZE)));
#endif

static uint32_t align8(uint32_t value) {
    return (uint32_t)((value + 7u) & ~7u);
}

static uintptr_t read_cr2_addr(void) {
    uintptr_t value;
#if defined(__x86_64__)
    __asm__ volatile ("mov %%cr2, %0" : "=r"(value));
#else
    uint32_t tmp;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(tmp));
    value = (uintptr_t)tmp;
#endif
    return value;
}

static void load_cr3_ptr(uintptr_t value) {
#if defined(__x86_64__)
    __asm__ volatile ("mov %0, %%cr3" : : "r"(value) : "memory");
#else
    __asm__ volatile ("mov %0, %%cr3" : : "r"((uint32_t)value) : "memory");
#endif
}

static void enable_paging_bit(void) {
#if defined(__x86_64__)
    uintptr_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= (uintptr_t)(1ull << 31);
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0) : "memory");
#else
    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= (uint32_t)(1u << 31);
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0) : "memory");
#endif
}

static int mb2_has_usable_region(uint32_t boot_info_ptr) {
    const mb2_info_t* info;
    const uint8_t* end;
    const mb2_tag_t* tag;

    if (boot_info_ptr == 0u) {
        return 0;
    }

    info = (const mb2_info_t*)(uintptr_t)boot_info_ptr;
    end = ((const uint8_t*)info) + info->total_size;
    tag = (const mb2_tag_t*)(((const uint8_t*)info) + 8u);

    while ((const uint8_t*)tag < end) {
        if (tag->type == 0u) {
            break;
        }
        if (tag->size < sizeof(mb2_tag_t)) {
            break;
        }

        if (tag->type == 6u) {
            const mb2_mmap_tag_t* mmap = (const mb2_mmap_tag_t*)tag;
            const uint8_t* entry_ptr = ((const uint8_t*)mmap) + sizeof(mb2_mmap_tag_t);
            const uint8_t* mmap_end = ((const uint8_t*)mmap) + mmap->size;
            if (mmap->entry_size < sizeof(mb2_mmap_entry_t)) {
                return 0;
            }

            while (entry_ptr + sizeof(mb2_mmap_entry_t) <= mmap_end) {
                const mb2_mmap_entry_t* entry = (const mb2_mmap_entry_t*)entry_ptr;
                if (entry->type == 1u && entry->len != 0u) {
                    return 1;
                }
                entry_ptr += mmap->entry_size;
            }
        }

        tag = (const mb2_tag_t*)(((const uint8_t*)tag) + align8(tag->size));
    }

    return 0;
}

#if defined(__x86_64__)
static void build_identity_tables_x64(void) {
    uint32_t i;
    uint64_t phys = 0u;

    for (i = 0; i < 512u; ++i) {
        g_pml4[i] = 0u;
        g_pdpt[i] = 0u;
        g_pd[i] = 0u;
    }

    for (i = 0; i < 32u; ++i) {
        uint32_t j;
        for (j = 0; j < 512u; ++j) {
            g_pt[i][j] = (phys & 0x000FFFFFFFFFF000ull) | 0x3ull;
            phys += PAGE_SIZE;
        }
    }

    for (i = 0; i < 32u; ++i) {
        g_pd[i] = (((uint64_t)(uintptr_t)&g_pt[i][0]) & 0x000FFFFFFFFFF000ull) | 0x3ull;
    }

    g_pdpt[0] = (((uint64_t)(uintptr_t)&g_pd[0]) & 0x000FFFFFFFFFF000ull) | 0x3ull;
    g_pml4[0] = (((uint64_t)(uintptr_t)&g_pdpt[0]) & 0x000FFFFFFFFFF000ull) | 0x3ull;
}
#else
static void build_identity_tables_x86(void) {
    uint32_t i;
    uint32_t phys = 0u;

    for (i = 0; i < 1024u; ++i) {
        g_pd[i] = 0u;
    }

    for (i = 0; i < X86_PT_COUNT; ++i) {
        uint32_t j;
        for (j = 0; j < 1024u; ++j) {
            g_pt[i][j] = (phys & 0xFFFFF000u) | 0x3u;
            phys += PAGE_SIZE;
        }
        g_pd[i] = (((uint32_t)(uintptr_t)&g_pt[i][0]) & 0xFFFFF000u) | 0x3u;
    }
}
#endif

int paging_core_init(uint32_t boot_magic, uint32_t boot_info_ptr) {
    if (g_paging_enabled != 0u) {
        return 0;
    }

    if (boot_magic == MB2_BOOTLOADER_MAGIC) {
        if (mb2_has_usable_region(boot_info_ptr) == 0) {
            klog_info("paging", "mb2 mmap missing usable region");
            return -1;
        }
        klog_info("paging", "init path: multiboot2");
    } else if (boot_magic == FLOPPY_MAGIC) {
        klog_info("paging", "init path: floppy fallback");
    } else {
        klog_info("paging", "init path: generic fallback");
    }

#if defined(__x86_64__)
    build_identity_tables_x64();
    load_cr3_ptr((uintptr_t)&g_pml4[0]);
#else
    build_identity_tables_x86();
    load_cr3_ptr((uintptr_t)&g_pd[0]);
#endif
    enable_paging_bit();

    g_paging_enabled = 1u;
    klog_info("paging", "enabled (identity, 4 KiB pages)");
    return 0;
}

uint8_t paging_core_is_enabled(void) {
    return g_paging_enabled;
}

uintptr_t paging_core_identity_limit(void) {
    return (uintptr_t)PAGING_IDENTITY_LIMIT;
}

void paging_core_handle_page_fault(void) {
    uintptr_t fault_addr = read_cr2_addr();

    tty_set_color(TTY_RED);
    tty_puts("[PAGE FAULT] addr=");
    tty_hex_u32((uint32_t)fault_addr);
    tty_putc('\n');
    panic("Unhandled page fault");
}


int paging_core_set_user_range(uintptr_t start, uintptr_t end, uint8_t writable) {
#if defined(__x86_64__)
    uintptr_t addr;
    if (start >= end || start < 0x00060000u ||
        end > (uintptr_t)PAGING_IDENTITY_LIMIT) return -1;
    start &= ~(uintptr_t)(PAGE_SIZE - 1u);
    end = (end + PAGE_SIZE - 1u) & ~(uintptr_t)(PAGE_SIZE - 1u);
    g_pml4[0] |= 0x4ull;
    g_pdpt[0] |= 0x4ull;
    for (addr = start; addr < end; addr += PAGE_SIZE) {
        uint32_t pd = (uint32_t)(addr >> 21);
        uint32_t pt = (uint32_t)((addr >> 12) & 511u);
        if (pd >= 32u) return -1;
        g_pd[pd] |= 0x4ull;
        g_pt[pd][pt] |= 0x4ull;
        if (writable) g_pt[pd][pt] |= 0x2ull;
        __asm__ volatile("invlpg (%0)" : : "r"(addr) : "memory");
    }
    return 0;
#else
    uintptr_t addr;

    if (start >= end || end > (uintptr_t)PAGING_IDENTITY_LIMIT) {
        return -1;
    }

    start &= ~(uintptr_t)(PAGE_SIZE - 1u);
    end = (end + PAGE_SIZE - 1u) & ~(uintptr_t)(PAGE_SIZE - 1u);

    for (addr = start; addr < end; addr += PAGE_SIZE) {
        uint32_t pd_index = (uint32_t)(addr >> 22);
        uint32_t pt_index = (uint32_t)((addr >> 12) & 0x3FFu);
        uint32_t entry;

        if (pd_index >= X86_PT_COUNT) {
            return -1;
        }

        g_pd[pd_index] |= 0x4u;
        entry = g_pt[pd_index][pt_index] | 0x4u;
        if (writable != 0u) {
            entry |= 0x2u;
        } else {
            entry &= ~0x2u;
        }
        g_pt[pd_index][pt_index] = entry;
        __asm__ volatile ("invlpg (%0)" : : "r"(addr) : "memory");
    }

    return 0;
#endif
}

#if defined(__x86_64__)
/* Each task keeps a distinct backing store for the SPRG v1 virtual window.
 * Only the selected task's pages have U/S permission. Kernel identity
 * mappings outside that window remain supervisor-only.
 * Caller must hold interrupts disabled on the single CPU.
 */
void paging_task_map(uintptr_t backing) {
    uintptr_t va;
    g_pml4[0] |= 4ull;
    g_pdpt[0] |= 4ull;
    g_pd[0] |= 4ull;
    for (va = 0x60000u; va < 0x9f000u; va += PAGE_SIZE) {
        uintptr_t phys = backing ? backing + va - 0x60000u : va;
        g_pt[0][va >> 12] = (uint64_t)phys | (backing ? 7ull : 3ull);
    }
    load_cr3_ptr((uintptr_t)&g_pml4[0]);
}
#endif

#if !defined(__x86_64__)
void paging_task_map(uintptr_t backing) {
    uintptr_t va;
    g_pd[0] |= 4u;
    for (va = 0x60000u; va < 0x9f000u; va += PAGE_SIZE) {
        uintptr_t phys = backing ? backing + va - 0x60000u : va;
        g_pt[0][va >> 12] = (uint32_t)phys | (backing ? 7u : 3u);
    }
    load_cr3_ptr((uintptr_t)&g_pd[0]);
}
#endif

/* Private user tables retain supervisor identity mappings for kernel access
 * to page tables and physical frames. */
#include "mm_core.h"

#if defined(__x86_64__)
typedef uint64_t space_pte_t;
#define SPACE_ENTRIES 512u
#define SPACE_SHIFT 21u
static uint8_t space_nx;
#else
typedef uint32_t space_pte_t;
#define SPACE_ENTRIES 1024u
#define SPACE_SHIFT 22u
#endif

static paging_space_t active_space;

static space_pte_t* space_table(space_pte_t entry) {
    return (space_pte_t*)(uintptr_t)(entry & 0xfffff000u);
}

static space_pte_t* space_alloc_table(void) {
    space_pte_t* table = mm_core_alloc_page();
    uint32_t i;
    if (table) for (i = 0u; i < SPACE_ENTRIES; ++i) table[i] = 0u;
    return table;
}

static space_pte_t* space_dirs(paging_space_t space, uintptr_t addr, int create) {
    space_pte_t* root = (space_pte_t*)space;
#if defined(__x86_64__)
    space_pte_t* pdpt = space_table(root[0]);
    unsigned region = (unsigned)(addr >> 30);
    space_pte_t* dirs = space_table(pdpt[region]);
    if (!dirs && create) {
        dirs = space_alloc_table();
        if (dirs) pdpt[region] = (uintptr_t)dirs | 7u;
    }
    return dirs;
#else
    (void)addr; (void)create;
    return root;
#endif
}

paging_space_t paging_space_create(void) {
    space_pte_t* dirs = space_alloc_table();
    space_pte_t* low;
    uint32_t i;
    if (!dirs) return 0u;
    low = space_alloc_table();
    if (!low) { mm_core_free_page(dirs); return 0u; }
    for (i = 0u; i < SPACE_ENTRIES; ++i) {
        dirs[i] = g_pd[i];
        low[i] = (i * PAGE_SIZE) | 3u;
    }
    dirs[0] = (uintptr_t)low | 7u;
#if defined(__x86_64__)
    {
        space_pte_t* pdpt = space_alloc_table();
        space_pte_t* pml4 = space_alloc_table();
        uint32_t a, b, c, d;
        if (!pdpt || !pml4) {
            if (pdpt) mm_core_free_page(pdpt);
            if (pml4) mm_core_free_page(pml4);
            mm_core_free_page(low);
            mm_core_free_page(dirs);
            return 0u;
        }
        pdpt[0] = (uintptr_t)dirs | 7u;
        pml4[0] = (uintptr_t)pdpt | 7u;
        if (!space_nx) {
            __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000u));
            if (a >= 0x80000001u) {
                __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000001u));
                if (d & (1u << 20)) {
                    __asm__ volatile ("rdmsr" : "=a"(a), "=d"(d) : "c"(0xc0000080u));
                    a |= 1u << 11;
                    __asm__ volatile ("wrmsr" : : "a"(a), "d"(d), "c"(0xc0000080u));
                    space_nx = 1u;
                }
            }
        }
        return (paging_space_t)pml4;
    }
#else
    return (paging_space_t)dirs;
#endif
}

void paging_space_select(paging_space_t space) {
    if (active_space == space) return;
    active_space = space;
#if defined(__x86_64__)
    load_cr3_ptr(space ? space : (uintptr_t)g_pml4);
#else
    load_cr3_ptr(space ? space : (uintptr_t)g_pd);
#endif
}

static space_pte_t* space_entry(paging_space_t space, uintptr_t addr, int create) {
    unsigned index = (unsigned)(addr >> SPACE_SHIFT) & (SPACE_ENTRIES - 1u);
    space_pte_t* dirs;
    space_pte_t* table;
    if (!space || !((addr >= 0x60000u && addr < 0x9f000u) ||
                    (addr >= 0x40000000u && addr < 0xc0000000u))) return 0;
    dirs = space_dirs(space, addr, create);
    if (!dirs) return 0;
    table = space_table(dirs[index]);
    if (!table && create) {
        table = space_alloc_table();
        if (table) dirs[index] = (uintptr_t)table | 7u;
    }
    return table ? &table[(addr / PAGE_SIZE) & (SPACE_ENTRIES - 1u)] : 0;
}

static void space_flush(paging_space_t space, uintptr_t addr) {
    if (space == active_space)
        __asm__ volatile ("invlpg (%0)" : : "r"(addr) : "memory");
}

int paging_space_map(paging_space_t space, uintptr_t addr, uintptr_t phys, unsigned flags) {
    space_pte_t* entry = space_entry(space, addr, 1);
    space_pte_t value = phys | 5u;
    if (!entry) return -1;
    if (flags & PAGING_USER_WRITE) value |= 2u;
#if defined(__x86_64__)
    if (space_nx && !(flags & PAGING_USER_EXEC)) value |= (uint64_t)1u << 63u;
#endif
    *entry = value;
    space_flush(space, addr);
    return 0;
}

void paging_space_unmap(paging_space_t space, uintptr_t addr) {
    space_pte_t* entry = space_entry(space, addr, 0);
    if (!entry) return;
    *entry = 0u;
    space_flush(space, addr);
}

void paging_space_destroy(paging_space_t space) {
    space_pte_t* dirs;
    uint32_t i;
    if (!space) return;
    if (space == active_space) paging_space_select(0u);
    dirs = space_dirs(space, 0u, 0);
    for (i = 0u; i < SPACE_ENTRIES; ++i)
        if (dirs[i] && space_table(dirs[i]) != space_table(g_pd[i])) mm_core_free_page(space_table(dirs[i]));
#if defined(__x86_64__)
    {
        space_pte_t* pdpt = space_table(((space_pte_t*)space)[0]);
        uint32_t region;
        for (region = 1u; region <= 2u; ++region) {
            space_pte_t* extra = space_table(pdpt[region]);
            if (!extra) continue;
            for (i = 0u; i < SPACE_ENTRIES; ++i)
                if (extra[i]) mm_core_free_page(space_table(extra[i]));
            mm_core_free_page(extra);
        }
        mm_core_free_page(pdpt);
        mm_core_free_page((void*)space);
    }
#endif
    mm_core_free_page(dirs);
}

uintptr_t paging_fault_address(void) {
    return read_cr2_addr();
}
