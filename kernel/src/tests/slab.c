#include "heap.h"

#include <scene/arch.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/slab.h>
#include <scene/thread.h>

#define COUNT 1050U

static uint64_t *objects[COUNT];

static bool count_is(size_t pages, size_t live) {
    const struct scene_slab_stats stats = scene_slab_stats();
    return stats.pages == pages && stats.objects == live;
}

static bool exercise_small(void) {
    struct scene_slab_cache cache = SCENE_SLAB_CACHE(uint64_t);
    struct scene_slab_cache other = SCENE_SLAB_CACHE(uint64_t);
    const uint64_t before = scene_physical_free_pages();
    for (size_t i = 0; i < COUNT; ++i) {
        objects[i] = scene_slab_allocate(&cache);
        if (objects[i] == 0 || *objects[i] != 0 ||
            (uintptr_t)objects[i] % _Alignof(uint64_t) != 0) {
            return false;
        }
        *objects[i] = UINT64_MAX - i;
    }
    uint64_t physical;
    if (!count_is(3U, COUNT) || scene_physical_free_pages() != before - 3U ||
        !scene_paging_translate((uintptr_t)objects[0], &physical) ||
        scene_physical_free(physical & ~(SCENE_PAGE_SIZE - 1U)) ||
        scene_physical_reserve(physical, 1U) || scene_heap_free(objects[0]) ||
        scene_slab_free(&other, objects[0]) || scene_slab_free(&cache, 0) ||
        scene_slab_free(&cache, (uint8_t *)objects[0] + 1U) ||
        scene_slab_free(&cache, (void *)(uintptr_t)UINT64_C(0xffffcffee0000080))) {
        return false;
    }
    /* Free a slot on a full page away from the list head. */
    if (!scene_slab_free(&cache, objects[80]) || scene_slab_free(&cache, objects[80]) ||
        !count_is(3U, COUNT - 1U)) {
        return false;
    }
    uint64_t *reused = scene_slab_allocate(&cache);
    if (reused != objects[80] || *reused != 0) {
        return false;
    }
    *reused = UINT64_MAX - 80U;
    for (size_t pass = 0; pass < 2U; ++pass) {
        for (size_t i = pass; i < COUNT; i += 2U) {
            if (*objects[i] != UINT64_MAX - i || !scene_slab_free(&cache, objects[i])) {
                return false;
            }
        }
        if (pass == 0 && !count_is(3U, COUNT / 2U)) {
            return false;
        }
    }
    return !scene_slab_free(&cache, objects[0]) && count_is(0, 0) &&
        scene_physical_free_pages() == before;
}

static bool exercise_alignment(void) {
    struct scene_slab_cache bad = {.size = 0, .alignment = 8U};
    if (scene_slab_allocate(0) != 0 || scene_slab_allocate(&bad) != 0) {
        return false;
    }
    bad.size = 1U;
    bad.alignment = 3U;
    if (scene_slab_allocate(&bad) != 0) {
        return false;
    }
    bad.size = SCENE_PAGE_SIZE;
    bad.alignment = 8U;
    if (scene_slab_allocate(&bad) != 0) {
        return false;
    }
    struct scene_slab_cache odd = {.size = 77U, .alignment = 128U};
    struct scene_slab_cache large = {.size = 2048U, .alignment = 2048U};
    uint8_t *a = scene_slab_allocate(&odd);
    uint8_t *b = scene_slab_allocate(&odd);
    uint8_t *c = scene_slab_allocate(&large);
    uint8_t *d = scene_slab_allocate(&large);
    if (a == 0 || b == 0 || c == 0 || d == 0 || !count_is(3U, 4U) ||
        (uintptr_t)a % 128U != 0 || (uintptr_t)b % 128U != 0 ||
        (uintptr_t)c % 2048U != 0 || (uintptr_t)d % 2048U != 0 ||
        scene_slab_free(&odd, c) || scene_slab_free(&large, b)) {
        return false;
    }
    a[76] = 1U;
    b[76] = 2U;
    c[2047] = 3U;
    d[2047] = 4U;
    return a[76] == 1U && b[76] == 2U && c[2047] == 3U && d[2047] == 4U &&
        scene_slab_free(&odd, b) && count_is(3U, 3U) &&
        scene_slab_free(&large, c) && count_is(2U, 2U) &&
        scene_slab_free(&odd, a) && count_is(1U, 1U) &&
        scene_slab_free(&large, d) && count_is(0, 0);
}

bool scene_test_slab(void) {
    const uint64_t free = scene_physical_free_pages();
    const size_t tables = scene_paging_owned_table_count();
    if (!count_is(0, 0) || !exercise_small() || !scene_thread_preempt_disable()) {
        return false;
    }
    const bool nested = exercise_alignment() && scene_thread_preempt_depth() == 1U;
    if (!scene_thread_preempt_enable() || !nested) {
        return false;
    }
    scene_log_line("Slab alignment, reuse and ownership: verified");
    return scene_physical_free_pages() == free && scene_paging_owned_table_count() == tables &&
        scene_heap_allocated_bytes() == 0 && scene_arch_interrupts_enabled() &&
        scene_thread_preempt_depth() == 0;
}
