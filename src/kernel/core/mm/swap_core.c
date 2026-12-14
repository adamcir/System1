#include "swap_core.h"
#include "mm_core.h"
#include "posix_errno.h"
#include "swap_storage_core.h"

#define SWAP_AREA_COUNT SYSTEM1_SWAP_CAP
#define SWAP_NAME_CAP SYSTEM1_SWAP_NAME_CAP
#define SECTORS_PER_PAGE (SWAP_PAGE_BYTES / 512u)
#define SWAP_SLOT_SHIFT 29u
#define SWAP_SLOT_MASK ((1u << SWAP_SLOT_SHIFT) - 1u)

typedef struct {
    char name[SWAP_NAME_CAP];
    block_device_t* device;
    uint32_t first_lba;
    uint32_t page_count;
    uint32_t used_count;
    uint32_t next_page;
    uint8_t* used_pages;
    uint8_t draining;
} swap_area_t;

static swap_area_t areas[SWAP_AREA_COUNT];
static void* migration_page;

static int names_match(const char* a, const char* b) {
    uint32_t i;
    if (!a || !b) return 0;
    for (i = 0u; i < SWAP_NAME_CAP; ++i) {
        if (a[i] != b[i]) return 0;
        if (!a[i]) return 1;
    }
    return 0;
}

static swap_area_t* find_area(const char* name) {
    uint32_t i;
    for (i = 0u; i < SWAP_AREA_COUNT; ++i)
        if (areas[i].device && names_match(areas[i].name, name)) return &areas[i];
    return 0;
}

static uint32_t slot_handle(const swap_area_t* area, uint32_t page) {
    return (((uint32_t)(area - areas) << SWAP_SLOT_SHIFT) | page) + 1u;
}

static int page_used(const swap_area_t* area, uint32_t page) {
    return (area->used_pages[page / 8u] & (1u << (page % 8u))) != 0u;
}

static uint32_t page_lba(const swap_area_t* area, uint32_t page) {
    return area->first_lba + page * SECTORS_PER_PAGE;
}

static swap_area_t* find_slot(uint32_t handle, uint32_t* page) {
    swap_area_t* area;
    if (handle == 0u) return 0;
    --handle;
    area = &areas[handle >> SWAP_SLOT_SHIFT];
    *page = handle & SWAP_SLOT_MASK;
    if (!area->device || *page >= area->page_count || !page_used(area, *page))
        return 0;
    return area;
}

int swap_enable_area(const char* name) {
    block_device_t* device = 0;
    swap_area_t* spare = 0;
    uint8_t* bitmap;
    uint32_t first_lba = 0u, pages = 0u, end_lba, bitmap_size, name_len, i;
    int rc;

    if (!name || !name[0]) return -POSIX_EINVAL;
    for (name_len = 0u; name_len < SWAP_NAME_CAP && name[name_len]; ++name_len) {}
    if (name_len == SWAP_NAME_CAP) return -POSIX_EINVAL;
    if (find_area(name)) return -POSIX_EEXIST;
    rc = swap_storage_lookup(name, &device, &first_lba, &pages);
    if (rc < 0) return rc;
    if (!device || !device->read || !device->write || device->sector_size != 512u ||
        first_lba == 0u || first_lba > device->sector_count ||
        pages == 0u || pages > (device->sector_count - first_lba) / SECTORS_PER_PAGE)
        return -POSIX_EINVAL;

    end_lba = first_lba + pages * SECTORS_PER_PAGE;
    for (i = 0u; i < SWAP_AREA_COUNT; ++i) {
        swap_area_t* area = &areas[i];
        if (!area->device && !spare) spare = area;
        if (area->device == device && first_lba - 1u < page_lba(area, area->page_count) &&
            area->first_lba - 1u < end_lba)
            return -POSIX_EEXIST;
    }
    if (!spare) return -POSIX_ENOSPC;

    bitmap_size = (pages + 7u) / 8u;
    bitmap = kmalloc_core(bitmap_size);
    if (!bitmap) return -POSIX_ENOSPC;
    if (!migration_page) {
        migration_page = mm_core_alloc_page();
        if (!migration_page) {
            kfree_core(bitmap);
            return -POSIX_ENOSPC;
        }
    }
    for (i = 0u; i < bitmap_size; ++i) bitmap[i] = 0u;
    for (i = 0u; i <= name_len; ++i) spare->name[i] = name[i];
    spare->first_lba = first_lba;
    spare->page_count = pages;
    spare->used_count = 0u;
    spare->next_page = 0u;
    spare->used_pages = bitmap;
    spare->draining = 0u;
    spare->device = device;
    return 0;
}

int swap_area_stats(const char* name, uint32_t* total, uint32_t* used) {
    const swap_area_t* area = find_area(name);
    if (!area) return -POSIX_ENOENT;
    if (total) *total = area->page_count;
    if (used) *used = area->used_count;
    return 0;
}

int swap_list_areas(system1_swap_info_t* out, unsigned cap) {
    unsigned n = 0u;
    if (!out || !cap) return -POSIX_EINVAL;
    for (unsigned i = 0u; i < SWAP_AREA_COUNT && n < cap; ++i) {
        const swap_area_t* a = &areas[i];
        if (!a->device) continue;
        for (unsigned j = 0; j < SWAP_NAME_CAP; ++j)
            out[n].name[j] = a->name[j];
        out[n].total_pages = a->page_count;
        out[n].used_pages = a->used_count;
        ++n;
    }
    return (int)n;
}
static int alloc_write(const void* aligned_page, uint32_t* slot, swap_area_t* target) {
    uint32_t i;
    int rc = -POSIX_ENOSPC;
    if (!slot || !aligned_page) return -POSIX_EINVAL;
    *slot = 0u;
    for (i = 0u; i < SWAP_AREA_COUNT; ++i) {
        swap_area_t* area = &areas[i];
        uint32_t page;
        if ((target && area != target) || !area->device || area->draining || area->used_count == area->page_count)
            continue;

        page = area->next_page;
        while (page_used(area, page)) {
            if (++page == area->page_count) page = 0u;
        }
        if (block_core_write(area->device, page_lba(area, page),
                             SECTORS_PER_PAGE, aligned_page) != FS_OK) {
            rc = -POSIX_EIO;
            continue;
        }
        area->used_pages[page / 8u] |= (uint8_t)(1u << (page % 8u));
        ++area->used_count;
        area->next_page = page + 1u == area->page_count ? 0u : page + 1u;
        *slot = slot_handle(area, page);
        return 0;
    }
    return rc;
}

int swap_alloc_write(const void* aligned_page, uint32_t* slot) {
    return alloc_write(aligned_page, slot, 0);
}
int swap_read(uint32_t slot, void* aligned_page) {
    uint32_t page;
    const swap_area_t* area = find_slot(slot, &page);
    if (!area || !aligned_page) return -POSIX_EINVAL;
    return block_core_read(area->device, page_lba(area, page),
                           SECTORS_PER_PAGE, aligned_page) == FS_OK ? 0 : -POSIX_EIO;
}

void swap_free(uint32_t slot) {
    uint32_t page;
    swap_area_t* area = find_slot(slot, &page);
    if (!area) return;
    area->used_pages[page / 8u] &= (uint8_t)~(1u << (page % 8u));
    --area->used_count;
}

static void release_area(swap_area_t* area) {
    uint32_t i;
    area->device = 0;
    kfree_core(area->used_pages);
    area->used_pages = 0;
    for (i = 0u; i < SWAP_AREA_COUNT; ++i)
        if (areas[i].device) return;
    mm_core_free_page(migration_page);
    migration_page = 0;
}

static int drain_area(const char* name, swap_area_t* target, swap_move_page_t move) {
    swap_area_t* area = find_area(name);
    uint32_t page;
    int rc = 0;
    if (!area) return -POSIX_ENOENT;
    if (area == target || area->draining || (area->used_count && !move)) return -POSIX_EINVAL;

    if (target && area->used_count > target->page_count - target->used_count)
        return -POSIX_ENOSPC;
    area->draining = 1u;
    for (page = 0u; page < area->page_count && area->used_count; ++page) {
        uint32_t old_slot, new_slot = 0u;
        int write_rc;
        if (!page_used(area, page)) continue;
        old_slot = slot_handle(area, page);
        rc = swap_read(old_slot, migration_page);
        if (rc < 0) break;
        write_rc = alloc_write(migration_page, &new_slot, target);
        if (target && write_rc < 0) { rc = write_rc; break; }
        rc = move(old_slot, new_slot, migration_page);
        if (rc < 0) {
            swap_free(new_slot);
            if (rc == -POSIX_ENOSPC && write_rc == -POSIX_EIO) rc = write_rc;
            break;
        }
        swap_free(old_slot);
    }
    area->draining = 0u;
    if (rc == 0) release_area(area);
    return rc;
}

int swap_disable_area(const char* name, swap_move_page_t move) {
    return drain_area(name, 0, move);
}
int swap_redirect_area(const char* source, const char* target, swap_move_page_t move) {
    swap_area_t* from = find_area(source);
    swap_area_t* to = find_area(target);
    int rc;
    if (!from) return -POSIX_ENOENT;
    if (from == to) return -POSIX_EINVAL;
    if (!to) {
        rc = swap_enable_area(target);
        if (rc < 0) return rc;
        to = find_area(target);
    }
    /* A failed migration retains source and destination; completed
       moves remain valid, and old slots are retired only after success. */
    return drain_area(source, to, move);
}
