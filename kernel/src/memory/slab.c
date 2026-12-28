#include <scene/log.h>
#include <scene/physical.h>
#include <scene/slab.h>

#include "guard.h"
#include "slab_internal.h"

#define BITS 64U
#define MIN_STRIDE sizeof(uint64_t)
#define WORDS (SCENE_PAGE_SIZE / MIN_STRIDE / BITS)

struct scene_slab_page {
    struct scene_slab_page *next;
    size_t count;
    uint64_t occupied[WORDS];
};

struct slab_layout {
    size_t offset;
    size_t stride;
    size_t capacity;
};

static struct scene_slab_stats usage;

static bool layout_for(const struct scene_slab_cache *cache, struct slab_layout *layout) {
    if (cache == 0 || cache->size == 0 || cache->size > SCENE_PAGE_SIZE ||
        cache->alignment == 0 || cache->alignment > SCENE_PAGE_SIZE ||
        (cache->alignment & (cache->alignment - 1U)) != 0) {
        return false;
    }
    const size_t align = cache->alignment < MIN_STRIDE ? MIN_STRIDE : cache->alignment;
    const size_t mask = align - 1U;
    layout->offset = (sizeof(struct scene_slab_page) + mask) & ~mask;
    layout->stride = (cache->size + mask) & ~mask;
    layout->capacity = (SCENE_PAGE_SIZE - layout->offset) / layout->stride;
    return layout->capacity != 0;
}

static void move_page(struct scene_slab_page **source, struct scene_slab_page **target) {
    struct scene_slab_page *page = *source;
    *source = page->next;
    page->next = *target;
    *target = page;
}

static void *allocate(struct scene_slab_cache *cache, const struct slab_layout *layout) {
    struct scene_slab_page *page = cache->partial;
    if (page == 0) {
        page = scene_slab_page_acquire();
        if (page == 0) {
            return 0;
        }
        for (size_t i = 0; i < WORDS; ++i) {
            page->occupied[i] = 0;
        }
        page->next = 0;
        page->count = 0;
        cache->partial = page;
        ++usage.pages;
    }
    size_t word = 0;
    while (word < WORDS && page->occupied[word] == UINT64_MAX) {
        ++word;
    }
    if (word == WORDS) {
        scene_panic("Full slab on partial list");
    }
    const unsigned bit = (unsigned)__builtin_ctzll(~page->occupied[word]);
    const size_t slot = word * BITS + bit;
    if (slot >= layout->capacity) {
        scene_panic("Slab bitmap out of range");
    }
    page->occupied[word] |= UINT64_C(1) << bit;
    ++usage.objects;
    if (++page->count == layout->capacity) {
        move_page(&cache->partial, &cache->full);
    }
    uint8_t *object = (uint8_t *)page + layout->offset + slot * layout->stride;
    volatile uint8_t *bytes = object;
    for (size_t i = 0; i < cache->size; ++i) {
        bytes[i] = 0;
    }
    return object;
}

/* Only dereference pages linked into this cache. A stale, foreign or
 * unmapped object pointer never provides the address of a trusted header. */
static struct scene_slab_page **find_page(struct scene_slab_page **link, uintptr_t base) {
    while (*link != 0 && (uintptr_t)*link != base) {
        link = &(*link)->next;
    }
    return link;
}

static bool release(struct scene_slab_cache *cache, const struct slab_layout *layout,
        uintptr_t address) {
    const uintptr_t base = address & ~(SCENE_PAGE_SIZE - 1U);
    if (address - base < layout->offset) {
        return false;
    }
    const size_t offset = address - base - layout->offset;
    const size_t slot = offset / layout->stride;
    if (offset % layout->stride != 0 || slot >= layout->capacity) {
        return false;
    }
    struct scene_slab_page **link = find_page(&cache->partial, base);
    if (*link == 0) {
        link = find_page(&cache->full, base);
    }
    struct scene_slab_page *page = *link;
    const uint64_t mask = UINT64_C(1) << (slot % BITS);
    if (page == 0 || (page->occupied[slot / BITS] & mask) == 0) {
        return false;
    }
    page->occupied[slot / BITS] &= ~mask;
    --usage.objects;
    if (--page->count == 0) {
        *link = page->next;
        --usage.pages;
        if (!scene_slab_page_release(page)) {
            scene_panic("Slab frame ownership lost");
        }
    } else if (page->count + 1U == layout->capacity) {
        move_page(link, &cache->partial);
    }
    return true;
}

void *scene_slab_allocate(struct scene_slab_cache *cache) {
    struct slab_layout layout;
    if (!layout_for(cache, &layout)) {
        return 0;
    }
    const bool acquired = scene_memory_guard_enter();
    void *result = allocate(cache, &layout);
    scene_memory_guard_leave(acquired);
    return result;
}

bool scene_slab_free(struct scene_slab_cache *cache, void *object) {
    struct slab_layout layout;
    if (object == 0 || !layout_for(cache, &layout)) {
        return false;
    }
    const bool acquired = scene_memory_guard_enter();
    const bool released = release(cache, &layout, (uintptr_t)object);
    scene_memory_guard_leave(acquired);
    return released;
}

struct scene_slab_stats scene_slab_stats(void) {
    const bool acquired = scene_memory_guard_enter();
    const struct scene_slab_stats snapshot = usage;
    scene_memory_guard_leave(acquired);
    return snapshot;
}
