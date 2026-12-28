#include <scene/physical.h>

#include "guard.h"
#include "slab_internal.h"

#include <stddef.h>
#include <stdint.h>

/* Half-open intervals in physical frame numbers. No arithmetic on a rounded
 * byte end, which can exceed UINT64_MAX for the last physical page. */
struct frame_range {
    uint64_t first;
    uint64_t end;
};

enum page_state {
    PAGE_FREE,
    PAGE_RESERVED,
    PAGE_METADATA,
    PAGE_SINGLE,
    PAGE_HEAD,
    PAGE_BODY,
    PAGE_TAIL,
    PAGE_SLAB
};

struct allocator_region {
    struct frame_range frames;
    size_t hint;
    volatile uint8_t *bitmap;
};

#define FRAMES_PER_BITMAP_PAGE (2U * SCENE_PAGE_SIZE)
#define LOW_MEMORY_FRAMES (UINT64_C(0x100000) / SCENE_PAGE_SIZE)

static struct frame_range early[SCENE_PHYSICAL_EARLY_RANGES] = {
    {0, LOW_MEMORY_FRAMES}
};
static size_t early_count = 1;
static struct allocator_region regions[SCENE_BOOT_MAX_USABLE_REGIONS];
static size_t region_count;
static size_t region_hint;
static uint64_t free_pages;
static uint64_t metadata_pages;
static uint64_t reserved_pages;
static uint64_t hhdm_offset;

static bool intersects(struct frame_range a, struct frame_range b) {
    return a.first < b.end && b.first < a.end;
}

/* Keep early exclusions sorted and coalesced without using the heap. */
static bool reserve_early(struct frame_range span) {
    size_t first = 0;
    while (first < early_count && early[first].end < span.first) {
        ++first;
    }
    size_t after = first;
    while (after < early_count && early[after].first <= span.end) {
        if (early[after].first < span.first) {
            span.first = early[after].first;
        }
        if (early[after].end > span.end) {
            span.end = early[after].end;
        }
        ++after;
    }
    if (first == after) {
        if (early_count == SCENE_PHYSICAL_EARLY_RANGES) {
            return false;
        }
        for (size_t i = early_count; i > first; --i) {
            early[i] = early[i - 1U];
        }
        ++early_count;
    } else {
        for (size_t i = after; i < early_count; ++i) {
            early[first + 1U + i - after] = early[i];
        }
        early_count -= after - first - 1U;
    }
    early[first] = span;
    return true;
}

/* Two four-bit states per byte. The head/body/tail encoding makes the exact
 * extent verifiable without external allocation records or a second bitmap. */
static enum page_state state_at(const struct allocator_region *region, size_t page) {
    const unsigned shift = (unsigned)(page & 1U) * 4U;
    return (enum page_state)((region->bitmap[page / 2U] >> shift) & 15U);
}

static void set_state(struct allocator_region *region, size_t page, enum page_state state) {
    volatile uint8_t *byte = &region->bitmap[page / 2U];
    const unsigned shift = (unsigned)(page & 1U) * 4U;
    *byte = (uint8_t)((*byte & ~(15U << shift)) | ((unsigned)state << shift));
}

static bool visit_reservation(struct frame_range span, bool commit) {
    for (size_t i = 0; i < region_count; ++i) {
        struct allocator_region *r = &regions[i];
        if (!intersects(r->frames, span)) {
            continue;
        }
        const size_t first = span.first > r->frames.first ? span.first - r->frames.first : 0;
        const uint64_t end = span.end < r->frames.end ? span.end : r->frames.end;
        for (size_t page = first; page < end - r->frames.first; ++page) {
            const enum page_state state = state_at(r, page);
            if (state == PAGE_RESERVED) {
                continue;
            }
            if (state != PAGE_FREE) {
                return false;
            }
            if (commit) {
                set_state(r, page, PAGE_RESERVED);
                --free_pages;
                ++reserved_pages;
            }
        }
    }
    return true;
}

bool scene_physical_reserve(uint64_t base, uint64_t length) {
    if (length == 0 || base > UINT64_MAX - (length - 1U)) {
        return false;
    }
    const struct frame_range span = {
        base / SCENE_PAGE_SIZE, (base + (length - 1U)) / SCENE_PAGE_SIZE + 1U
    };
    if (region_count == 0) {
        return reserve_early(span);
    }
    const bool acquired = scene_memory_guard_enter();
    const bool result = visit_reservation(span, false) && visit_reservation(span, true);
    scene_memory_guard_leave(acquired);
    return result;
}

static uint64_t bitmap_frames(struct frame_range range) {
    return (range.end - range.first + FRAMES_PER_BITMAP_PAGE - 1U) / FRAMES_PER_BITMAP_PAGE;
}

static bool place_bitmap(struct frame_range range, uint64_t *frame) {
    const uint64_t count = bitmap_frames(range);
    uint64_t candidate = range.first;
    uint64_t available = range.end - range.first;
    for (size_t i = 0; i < early_count && early[i].first < range.end; ++i) {
        if (!intersects(range, early[i])) {
            continue;
        }
        const uint64_t first = early[i].first > range.first ? early[i].first : range.first;
        const uint64_t end = early[i].end < range.end ? early[i].end : range.end;
        available -= end - first;
        if (early[i].first < candidate + count && early[i].end > candidate) {
            candidate = early[i].end;
        }
    }
    if (available <= count || candidate + count > range.end) {
        return false;
    }
    *frame = candidate;
    return true;
}

bool scene_physical_init(const struct scene_boot_info *boot_info) {
    if (region_count != 0 || boot_info == 0 || boot_info->hhdm_offset == 0 ||
        boot_info->usable_region_count > SCENE_BOOT_MAX_USABLE_REGIONS) {
        return false;
    }

    /* Validate all frame ranges before writing through the direct map. */
    size_t count = 0;
    for (size_t i = 0; i < boot_info->usable_region_count; ++i) {
        const struct scene_physical_region *source = &boot_info->usable_regions[i];
        if (source->base > UINT64_MAX - source->length) {
            return false;
        }
        const struct frame_range range = {
            source->base / SCENE_PAGE_SIZE + (source->base % SCENE_PAGE_SIZE != 0),
            (source->base + source->length) / SCENE_PAGE_SIZE
        };
        uint64_t frame;
        if (range.first >= range.end || !place_bitmap(range, &frame)) {
            continue;
        }
        if (range.end * SCENE_PAGE_SIZE - 1U > UINT64_MAX - boot_info->hhdm_offset) {
            return false;
        }
        for (size_t j = 0; j < count; ++j) {
            if (intersects(range, regions[j].frames)) {
                return false;
            }
        }
        struct allocator_region *r = &regions[count++];
        r->frames = range;
        r->hint = frame - range.first;
        r->bitmap = (volatile uint8_t *)(uintptr_t)(
            boot_info->hhdm_offset + frame * SCENE_PAGE_SIZE
        );
    }
    for (size_t i = 0; i < count; ++i) {
        struct allocator_region *r = &regions[i];
        const size_t pages = bitmap_frames(r->frames);
        for (size_t byte = 0; byte < pages * SCENE_PAGE_SIZE; ++byte) {
            r->bitmap[byte] = 0;
        }
        for (size_t page = 0; page < pages; ++page) {
            set_state(r, r->hint + page, PAGE_METADATA);
        }
        r->hint = 0;
        free_pages += r->frames.end - r->frames.first - pages;
        metadata_pages += pages;
    }
    region_count = count;
    hhdm_offset = boot_info->hhdm_offset;
    for (size_t i = 0; i < early_count; ++i) {
        if (!visit_reservation(early[i], true)) {
            return false;
        }
    }
    return free_pages != 0;
}

static enum page_state extent_state(size_t offset, size_t count, enum page_state single) {
    if (count == 1U) {
        return single;
    }
    if (offset == 0) {
        return PAGE_HEAD;
    }
    return offset == count - 1U ? PAGE_TAIL : PAGE_BODY;
}

/* Stop limits candidate starts only. A run found on the second pass can
 * extend beyond the hint, but cannot wrap or cross a physical region. */
static bool find_run(const struct allocator_region *r, size_t start, size_t stop,
        size_t count, size_t alignment, size_t *result) {
    const size_t pages = r->frames.end - r->frames.first;
    const uint64_t mask = alignment - 1U;
    while (start < stop) {
        const uint64_t frame = (r->frames.first + start + mask) & ~mask;
        const size_t page = frame - r->frames.first;
        if (page >= stop || count > pages - page) {
            break;
        }
        size_t offset = 0;
        while (offset < count && state_at(r, page + offset) == PAGE_FREE) {
            ++offset;
        }
        if (offset == count) {
            *result = page;
            return true;
        }
        start = page + offset + 1U;
    }
    return false;
}

static bool allocate_run(size_t count, size_t alignment, uint64_t *address,
        enum page_state single) {
    if (address == 0 || count == 0 || count > free_pages || alignment == 0 ||
        (alignment & (alignment - 1U)) != 0 || alignment > UINT64_MAX / SCENE_PAGE_SIZE) {
        return false;
    }
    for (size_t offset = 0; offset < region_count; ++offset) {
        const size_t index = (region_hint + offset) % region_count;
        struct allocator_region *r = &regions[index];
        const size_t pages = r->frames.end - r->frames.first;
        size_t page;
        if (!find_run(r, r->hint, pages, count, alignment, &page) &&
            !find_run(r, 0, r->hint, count, alignment, &page)) {
            continue;
        }
        for (size_t j = 0; j < count; ++j) {
            set_state(r, page + j, extent_state(j, count, single));
        }
        r->hint = (page + count) % pages;
        region_hint = index;
        free_pages -= count;
        *address = (r->frames.first + page) * SCENE_PAGE_SIZE;
        return true;
    }
    return false;
}

static bool free_run(uint64_t address, size_t count, enum page_state single) {
    if (count == 0 || address % SCENE_PAGE_SIZE != 0) {
        return false;
    }
    const uint64_t frame = address / SCENE_PAGE_SIZE;
    for (size_t i = 0; i < region_count; ++i) {
        struct allocator_region *r = &regions[i];
        if (frame < r->frames.first || frame >= r->frames.end) {
            continue;
        }
        if (count > r->frames.end - frame) {
            return false;
        }
        const size_t page = frame - r->frames.first;
        for (size_t j = 0; j < count; ++j) {
            if (state_at(r, page + j) != extent_state(j, count, single)) {
                return false;
            }
        }
        for (size_t j = 0; j < count; ++j) {
            set_state(r, page + j, PAGE_FREE);
        }
        if (page < r->hint) {
            r->hint = page;
        }
        region_hint = i;
        free_pages += count;
        return true;
    }
    return false;
}

void *scene_slab_page_acquire(void) {
    uint64_t address;
    if (hhdm_offset % SCENE_PAGE_SIZE != 0 || !allocate_run(1U, 1U, &address, PAGE_SLAB)) {
        return 0;
    }
    return (void *)(uintptr_t)(hhdm_offset + address);
}

bool scene_slab_page_release(void *page) {
    const uintptr_t mapped = (uintptr_t)page;
    return mapped >= hhdm_offset && free_run(mapped - hhdm_offset, 1U, PAGE_SLAB);
}

bool scene_physical_allocate_contiguous(size_t count, size_t alignment_pages,
        uint64_t *physical_address) {
    const bool acquired = scene_memory_guard_enter();
    const bool allocated = allocate_run(count, alignment_pages, physical_address, PAGE_SINGLE);
    scene_memory_guard_leave(acquired);
    return allocated;
}

bool scene_physical_free_contiguous(uint64_t physical_address, size_t count) {
    const bool acquired = scene_memory_guard_enter();
    const bool released = free_run(physical_address, count, PAGE_SINGLE);
    scene_memory_guard_leave(acquired);
    return released;
}

bool scene_physical_allocate(uint64_t *physical_address) {
    return scene_physical_allocate_contiguous(1U, 1U, physical_address);
}

bool scene_physical_free(uint64_t physical_address) {
    return scene_physical_free_contiguous(physical_address, 1U);
}

uint64_t scene_physical_free_pages(void) {
    const bool acquired = scene_memory_guard_enter();
    const uint64_t value = free_pages;
    scene_memory_guard_leave(acquired);
    return value;
}

uint64_t scene_physical_metadata_pages(void) {
    return metadata_pages;
}

uint64_t scene_physical_reserved_pages(void) {
    const bool acquired = scene_memory_guard_enter();
    const uint64_t value = reserved_pages;
    scene_memory_guard_leave(acquired);
    return value;
}
