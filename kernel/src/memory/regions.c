#include "regions.h"
#include "guard.h"

#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>

/* Sparse virtual slots avoid fragmenting the budget. No page is committed
 * for unused space. Existing ELF mappings take precedence, including on
 * either guard page. No change to the executable address contract. */
#define START (UINT64_C(1) << 40)
#define STRIDE (SCENE_REGION_MAX + 2U * SCENE_PAGE_SIZE)
#define RESERVE_PAGES 1024U

_Static_assert(START + SCENE_REGION_COUNT * STRIDE < SCENE_USER_LIMIT / 2U,
    "Keep anonymous mappings below stack and TLS");
_Static_assert(SCENE_REGION_MAX % SCENE_PAGE_SIZE == 0, "Page-aligned maximum required");

static uintptr_t slot_base(size_t i) {
    return START + STRIDE * i + SCENE_PAGE_SIZE;
}

static void release_pages(scene_space_id space, uintptr_t base, size_t bytes) {
    while (bytes != 0) {
        bytes -= SCENE_PAGE_SIZE;
        if (!scene_space_unmap(space, base + bytes)) {
            scene_panic("Lost private region mapping");
        }
    }
}

static bool mapped(scene_space_id space, uintptr_t address) {
    uint64_t physical, flags;
    return scene_space_query(space, address, &physical, &flags);
}

int64_t scene_region_map(scene_space_id space, struct scene_regions *regions, size_t bytes) {
    if (bytes == 0 || bytes > SCENE_REGION_MAX) {
        return -SCENE_EINVAL;
    }
    const size_t length = (bytes + SCENE_PAGE_SIZE - 1U) & ~(SCENE_PAGE_SIZE - 1U);
    if (length > SCENE_REGION_BUDGET - regions->committed ||
        scene_physical_free_pages() < RESERVE_PAGES + length / SCENE_PAGE_SIZE) {
        return -SCENE_ENOMEM;
    }
    for (size_t i = 0; i < SCENE_REGION_COUNT; ++i) {
        const uintptr_t base = slot_base(i);
        if (regions->bytes[i] != 0 || mapped(space, base - SCENE_PAGE_SIZE) ||
            mapped(space, base + length)) {
            continue;
        }
        size_t done = 0;
        while (done < length) {
            /* Other processes can run between pages. Include the three
             * possible page-table frames in the low-memory check. */
            const bool acquired = scene_memory_guard_enter();
            const bool enough = scene_physical_free_pages() >= RESERVE_PAGES + 4U;
            const bool installed = enough && scene_space_map(space, base + done,
                SCENE_PAGE_USER | SCENE_PAGE_WRITABLE, 0, 0);
            scene_memory_guard_leave(acquired);
            if (!installed) {
                release_pages(space, base, done);
                if (!enough || !mapped(space, base + done)) {
                    return -SCENE_ENOMEM;
                }
                break;
            }
            done += SCENE_PAGE_SIZE;
        }
        if (done == length) {
            regions->bytes[i] = (uint32_t)length;
            regions->committed += (uint32_t)length;
            return (int64_t)base;
        }
    }
    return -SCENE_ENOSPC;
}

int64_t scene_region_seal(scene_space_id space, const struct scene_regions *regions,
        uintptr_t address, size_t length, uint64_t mode) {
    if (!length || length > SCENE_REGION_MAX || ((address | length) & (SCENE_PAGE_SIZE - 1U)) ||
        (mode != SCENE_LINK_READ && mode != SCENE_LINK_EXEC)) {
        return -SCENE_EINVAL;
    }
    for (size_t i = 0; i < SCENE_REGION_COUNT; ++i) {
        const uintptr_t base = slot_base(i);
        if (address < base || length > regions->bytes[i] ||
            address - base > regions->bytes[i] - length) {
            continue;
        }
        /* The only owner is this thread. Validate the entire span before
         * changing a leaf, including overlaps with previous seals. */
        for (size_t j = 0; j < length; j += SCENE_PAGE_SIZE) {
            uint64_t physical, flags;
            if (!scene_space_query(space, address + j, &physical, &flags) ||
                flags != (SCENE_PAGE_USER | SCENE_PAGE_WRITABLE)) {
                return -SCENE_EACCES;
            }
        }
        for (size_t j = 0; j < length; j += SCENE_PAGE_SIZE) {
            if (!scene_space_seal(space, address + j, mode == SCENE_LINK_EXEC)) {
                scene_panic("Linker region changed during sealing");
            }
        }
        return 0;
    }
    return -SCENE_EINVAL;
}

int64_t scene_region_unmap(scene_space_id space, struct scene_regions *regions, uintptr_t base) {
    for (size_t i = 0; i < SCENE_REGION_COUNT; ++i) {
        if (regions->bytes[i] != 0 && slot_base(i) == base) {
            release_pages(space, base, regions->bytes[i]);
            regions->committed -= regions->bytes[i];
            regions->bytes[i] = 0;
            return 0;
        }
    }
    return -SCENE_EINVAL;
}
