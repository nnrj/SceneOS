#include "physical.h"

#include <scene/arch.h>
#include <scene/log.h>
#include <scene/physical.h>
#include <scene/slab.h>
#include <scene/thread.h>

#define RUN 512U
#define CANARY UINT64_C(0x3141592653589793)
#define PER_BATCH (SCENE_PAGE_SIZE / sizeof(uint64_t) - 1U)

static uint64_t excluded;
static uint64_t direct_map;

static volatile uint64_t *words(uint64_t frame) {
    return (volatile uint64_t *)(uintptr_t)(direct_map + frame);
}

bool scene_test_physical_prepare(const struct scene_boot_info *info) {
    direct_map = info->hhdm_offset;
    for (size_t i = 0; i < info->usable_region_count; ++i) {
        const struct scene_physical_region *r = &info->usable_regions[i];
        if (r->base < UINT64_C(0x100000) || r->base % SCENE_PAGE_SIZE != 0 ||
            r->length < RUN * SCENE_PAGE_SIZE) {
            continue;
        }
        excluded = r->base;
        /* Insert out of order and bridge two disjoint spans, then repeat. */
        if (scene_physical_reserve(excluded, 0) ||
            scene_physical_reserve(UINT64_MAX, 2U) ||
            !scene_physical_reserve(excluded + 2U * SCENE_PAGE_SIZE, 1U) ||
            !scene_physical_reserve(excluded + 1U, 1U) ||
            !scene_physical_reserve(excluded + SCENE_PAGE_SIZE - 1U, 2U) ||
            !scene_physical_reserve(excluded + SCENE_PAGE_SIZE, 1U)) {
            return false;
        }
        for (size_t i_page = 0; i_page < 3U; ++i_page) {
            words(excluded + i_page * SCENE_PAGE_SIZE)[0] = CANARY + i_page;
        }
        return true;
    }
    return false;
}

/* Record the addresses in the allocated frames themselves. Only touch one
 * frame per batch, without assuming a particular QEMU memory size. */
static bool drain(uint64_t count, uint64_t *head) {
    uint64_t frame;
    *head = 0;
    for (uint64_t i = 0; i < count; ++i) {
        if (!scene_physical_allocate(&frame) || frame < UINT64_C(0x100000) ||
            (frame >= excluded && frame < excluded + 3U * SCENE_PAGE_SIZE)) {
            return false;
        }
        const size_t slot = i % (PER_BATCH + 1U);
        if (slot == 0) {
            words(frame)[0] = *head;
            *head = frame;
        } else {
            words(*head)[slot] = frame;
        }
    }
    frame = CANARY;
    struct scene_slab_cache cache = SCENE_SLAB_CACHE(uint64_t);
    return scene_physical_free_pages() == 0 && scene_slab_allocate(&cache) == 0 &&
        scene_slab_stats().pages == 0 && !scene_physical_allocate(&frame) &&
        !scene_physical_allocate_contiguous(2U, 1U, &frame) && frame == CANARY;
}

static bool restore(uint64_t count, uint64_t head) {
    while (count != 0) {
        const size_t slot = --count % (PER_BATCH + 1U);
        const uint64_t frame = words(head)[slot];
        if (!scene_physical_free(slot == 0 ? head : frame)) {
            return false;
        }
        if (slot == 0) {
            head = frame;
        }
    }
    return head == 0;
}

static bool check_only_run(uint64_t base) {
    uint64_t left = CANARY;
    uint64_t right;
    const uint64_t reserved = scene_physical_reserved_pages();
    if (scene_physical_free(base) || scene_physical_free(base + SCENE_PAGE_SIZE) ||
        scene_physical_free_contiguous(base + 1U, RUN) ||
        scene_physical_free_contiguous(base, 0) ||
        scene_physical_free_contiguous(base, SIZE_MAX) ||
        scene_physical_free_contiguous(base, RUN - 1U) ||
        scene_physical_free_contiguous(base, RUN + 1U) ||
        scene_physical_free_contiguous(base + SCENE_PAGE_SIZE, RUN - 1U) ||
        scene_physical_free_pages() != 0 || !scene_physical_free_contiguous(base, RUN) ||
        scene_physical_free_contiguous(base, RUN) || scene_physical_free_pages() != RUN ||
        !scene_physical_allocate_contiguous(2U, 1U, &left) || left != base ||
        !scene_physical_allocate_contiguous(RUN - 2U, 1U, &right) ||
        right != base + 2U * SCENE_PAGE_SIZE || scene_physical_free_contiguous(base, RUN) ||
        !scene_physical_free_contiguous(left, 2U)) {
        return false;
    }
    /* The last byte collides with a live allocation. Neither preceding
     * free frame may change. Then split the hole with one reserved page. */
    const uint64_t middle = base + RUN / 2U * SCENE_PAGE_SIZE;
    if (scene_physical_reserve(base, 2U * SCENE_PAGE_SIZE + 1U) ||
        scene_physical_free_pages() != 2U || scene_physical_reserved_pages() != reserved ||
        !scene_physical_free_contiguous(right, RUN - 2U) ||
        !scene_physical_reserve(middle + 1U, 1U) ||
        !scene_physical_reserve(middle, SCENE_PAGE_SIZE) || scene_physical_free(middle) ||
        scene_physical_reserved_pages() != reserved + 1U ||
        scene_physical_free_pages() != RUN - 1U ||
        scene_physical_allocate_contiguous(RUN / 2U + 1U, 1U, &left) || left != base ||
        !scene_physical_allocate_contiguous(RUN / 2U, RUN, &left) || left != base ||
        !scene_physical_allocate_contiguous(RUN / 2U - 1U, 1U, &right) ||
        right != middle + SCENE_PAGE_SIZE || scene_physical_free_pages() != 0) {
        return false;
    }
    return scene_physical_free_contiguous(left, RUN / 2U) &&
        scene_physical_free_contiguous(right, RUN / 2U - 1U);
}

bool scene_test_physical(const struct scene_boot_info *info) {
    const uint64_t before = scene_physical_free_pages();
    const uint64_t reserved = scene_physical_reserved_pages();
    const uint64_t metadata = scene_physical_metadata_pages();
    if (scene_physical_init(info) || before < RUN || reserved < 3U || metadata == 0 ||
        scene_physical_free(0) || scene_physical_free(excluded + 3U * SCENE_PAGE_SIZE) ||
        scene_physical_reserve(excluded + 3U * SCENE_PAGE_SIZE, 1U)) {
        return false;
    }
    for (size_t i = 0; i < 3U; ++i) {
        const uint64_t frame = excluded + i * SCENE_PAGE_SIZE;
        if (words(frame)[0] != CANARY + i || scene_physical_free(frame)) {
            return false;
        }
    }
    scene_log_line("Reserved pages survived bitmap placement: verified");
    uint64_t base = CANARY;
    if (scene_physical_allocate_contiguous(0, 1U, &base) ||
        scene_physical_allocate_contiguous(1U, 0, &base) ||
        scene_physical_allocate_contiguous(1U, 3U, &base) ||
        scene_physical_allocate_contiguous(SIZE_MAX, 1U, &base) ||
        scene_physical_allocate_contiguous(1U, 1U, 0) || base != CANARY ||
        !scene_physical_allocate_contiguous(RUN, RUN, &base) ||
        base % (RUN * SCENE_PAGE_SIZE) != 0 || scene_physical_free_pages() != before - RUN) {
        return false;
    }
    for (size_t i = 0; i < RUN; ++i) {
        words(base + i * SCENE_PAGE_SIZE)[0] = CANARY ^ i;
    }
    uint64_t head;
    if (!drain(before - RUN, &head)) {
        return false;
    }
    for (size_t i = 0; i < RUN; ++i) {
        if (words(base + i * SCENE_PAGE_SIZE)[0] != (CANARY ^ i)) {
            return false;
        }
    }
    if (!check_only_run(base)) {
        return false;
    }
    scene_log_line("Aligned extents, fragmentation and atomic release: verified");
    if (!restore(before - RUN, head) || scene_physical_free_pages() != before - 1U ||
        scene_physical_metadata_pages() != metadata ||
        scene_physical_reserved_pages() != reserved + 1U ||
        scene_thread_preempt_depth() != 0 || !scene_arch_interrupts_enabled()) {
        return false;
    }
    scene_log_line("Physical exhaustion and recovery: verified");
    return true;
}
