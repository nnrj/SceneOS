#include "heap.h"

#include <scene/arch.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/thread.h>

#define PAGE SCENE_PAGE_SIZE
#define FLOOR SCENE_HEAP_INITIAL_PAGES
#define SENTINEL UINT64_C(0xabcdef4189267754)

static bool rollback(void) {
    /* Leave a real conflicting mapping above an entirely absent PT. */
    const uint64_t conflict = SCENE_HEAP_BASE + 1027U * PAGE;
    if (!scene_paging_map_new(conflict, SCENE_PAGE_WRITABLE)) {
        return false;
    }
    volatile uint64_t *occupied = (volatile uint64_t *)(uintptr_t)conflict;
    *occupied = SENTINEL;
    uint64_t original;
    uint64_t frame;
    uint64_t *anchor = scene_heap_allocate(PAGE, 64U);
    if (anchor == 0 || !scene_paging_translate(conflict, &original)) {
        return false;
    }
    anchor[0] = SENTINEL + 1U;
    const uint64_t before = scene_physical_free_pages();
    const size_t tables = scene_paging_owned_table_count();
    const size_t bytes = scene_heap_allocated_bytes();
    if (scene_heap_allocate(1028U * PAGE, PAGE) != 0 || *occupied != SENTINEL ||
        anchor[0] != SENTINEL + 1U || scene_heap_allocated_bytes() != bytes ||
        scene_heap_committed_pages() != FLOOR || scene_physical_free_pages() != before ||
        scene_paging_owned_table_count() != tables ||
        !scene_paging_translate(conflict, &frame) || frame != original) {
        return false;
    }
    for (uint64_t cursor = SCENE_HEAP_BASE + FLOOR * PAGE; cursor < conflict; cursor += PAGE) {
        if (scene_paging_translate(cursor, &frame)) {
            return false;
        }
    }
    return scene_paging_unmap(conflict, &frame) && frame == original &&
        scene_physical_free(frame) && scene_heap_free(anchor);
}

static bool reclaim(void) {
    uint64_t *a = scene_heap_allocate(4U * PAGE, PAGE);
    void *b = scene_heap_allocate(3U * PAGE, PAGE);
    void *c = scene_heap_allocate(2U * PAGE, PAGE);
    uint8_t *d = scene_heap_allocate(PAGE + 1U, PAGE);
    if (a == 0 || b == 0 || c == 0 || d == 0 || scene_heap_init()) {
        return false;
    }
    const size_t peak = scene_heap_committed_pages();
    const uintptr_t last = (uintptr_t)d + PAGE;
    a[0] = SENTINEL;
    a[1] = UINT64_MAX;
    d[PAGE] = 42;
    if (scene_heap_free(a + 1U) || scene_heap_free(a + 2U) ||
        scene_heap_free(d + 1U) || scene_heap_free((void *)((uintptr_t)d - 1U)) ||
        !scene_heap_free(b) || scene_heap_free(b) || !scene_heap_free(c) ||
        scene_heap_committed_pages() != peak) {
        return false;
    }
    void *merged = scene_heap_allocate(5U * PAGE, PAGE);
    uint64_t frame;
    if (merged != b || scene_heap_committed_pages() != peak || !scene_heap_free(merged) ||
        !scene_paging_translate(last, &frame) || d[PAGE] != 42 ||
        !scene_heap_free(d) || scene_heap_free(d) || scene_heap_committed_pages() != 5U ||
        scene_paging_translate(last, &frame) ||
        scene_paging_translate(SCENE_HEAP_BASE + 5U * PAGE, &frame) || a[0] != SENTINEL) {
        return false;
    }
    /* The next free header would have crossed a page boundary. */
    void *partial = scene_heap_allocate(PAGE - 8U, PAGE);
    if (partial == 0 || scene_heap_committed_pages() != 7U) {
        return false;
    }
    void *extra = scene_heap_allocate(1U, 1U);
    return extra != 0 && scene_heap_committed_pages() == 8U &&
        scene_heap_free(extra) && scene_heap_committed_pages() == 7U &&
        scene_heap_free(partial) && scene_heap_committed_pages() == 5U &&
        scene_heap_free(a) && scene_heap_committed_pages() == FLOOR;
}

static bool capacity(void) {
    const size_t size = SCENE_HEAP_CAPACITY - PAGE;
    if (scene_heap_allocate(size + 1U, PAGE) != 0 ||
        scene_heap_allocate(SIZE_MAX, 1U) != 0 || scene_heap_allocate(1U, 0) != 0 ||
        scene_heap_allocate(1U, 3U) != 0 || scene_heap_allocate(0, PAGE) != 0 ||
        scene_heap_allocate(1U, UINT64_C(1) << 63U) != 0 ||
        scene_heap_committed_pages() != FLOOR) {
        return false;
    }
    uint8_t *bytes = scene_heap_allocate(size, PAGE);
    if ((uintptr_t)bytes != SCENE_HEAP_BASE + PAGE ||
        scene_heap_committed_pages() != SCENE_HEAP_CAPACITY / PAGE) {
        return false;
    }
    bytes[0] = 1U;
    bytes[size - 1U] = 2U;
    const uint64_t before = scene_physical_free_pages();
    return scene_heap_allocate(1U, 1U) == 0 && scene_physical_free_pages() == before &&
        bytes[0] == 1U && bytes[size - 1U] == 2U && scene_heap_free(bytes) &&
        !scene_heap_free(bytes);
}

static bool restored(uint64_t frames, size_t tables) {
    return scene_heap_committed_pages() == FLOOR && scene_heap_allocated_bytes() == 0 &&
        scene_physical_free_pages() == frames && scene_paging_owned_table_count() == tables &&
        scene_arch_interrupts_enabled() && scene_thread_preempt_depth() == 0;
}

bool scene_test_heap(void) {
    const uint64_t frames = scene_physical_free_pages();
    const size_t tables = scene_paging_owned_table_count();
    if (!restored(frames, tables) || !rollback() || !restored(frames, tables)) {
        return false;
    }
    scene_log_line("Partial heap growth rollback across page tables: verified");
    if (!reclaim() || !restored(frames, tables)) {
        return false;
    }
    scene_log_line("Heap coalescing and exact tail reclamation: verified");
    if (!capacity() || !restored(frames, tables)) {
        return false;
    }
    scene_log_line("Heap capacity and rejection without leaks: verified");
    return true;
}
