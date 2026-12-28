#include "thread_preempt.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/slab.h>
#include <scene/thread.h>

/* The last unmap in this range must release the scratch page tables. */
#define SCRATCH_BASE UINT64_C(0xffffb00000001000)
#define MEMORY_ROUNDS 8U
#define BLOCK_SIZE 12345U
#define EXTENT_PAGES 3U

static struct scene_slab_cache shared = SCENE_SLAB_CACHE(uint64_t);

static bool contains_frame(uint64_t base, uint64_t address) {
    return address >= base && address - base < EXTENT_PAGES * SCENE_PAGE_SIZE;
}

struct memory_probe {
    struct memory_probe *peer;
    uint64_t address;
    volatile uint64_t frame;
    volatile uint64_t backing;
    volatile uintptr_t block;
    volatile uintptr_t object;
    volatile size_t published;
    volatile size_t checked;
    volatile bool failed;
    bool complete;
};

/* BSP-only test rendezvous. A worker must retain its allocations until both
 * sides finish reading. Neither side yields, so PIT preemption is necessary. */
static bool wait_for_peer(struct memory_probe *peer, const volatile size_t *progress,
        size_t round) {
    const uint64_t start = scene_clock_monotonic_ns();
    while (*progress < round) {
        if (peer->failed || scene_clock_monotonic_ns() - start > UINT64_C(1000000000)) {
            return false;
        }
    }
    return true;
}

static bool round_trip(struct memory_probe *probe, size_t round) {
    uint64_t frame;
    uint64_t backing;
    if (!scene_physical_allocate_contiguous(EXTENT_PAGES, 4U, &frame) ||
        frame % (4U * SCENE_PAGE_SIZE) != 0 ||
        scene_physical_free(frame + SCENE_PAGE_SIZE) ||
        !scene_paging_map_new(probe->address, SCENE_PAGE_WRITABLE) ||
        !scene_paging_translate(probe->address, &backing) || contains_frame(frame, backing) ||
        scene_paging_map_new(probe->address, SCENE_PAGE_WRITABLE)) {
        return false;
    }
    uint8_t *block = scene_heap_allocate(BLOCK_SIZE, 64U);
    uint64_t *object = scene_slab_allocate(&shared);
    volatile uint8_t *bytes = block;
    volatile uint64_t *page = (volatile uint64_t *)(uintptr_t)probe->address;
    const size_t last = SCENE_PAGE_SIZE / sizeof(*page) - 1U;
    if (block == 0 || object == 0 || *object != 0 || ((uintptr_t)block & 63U) != 0 ||
        page[0] != 0 || page[last] != 0 || scene_thread_preempt_depth() != 0 ||
        !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t sentinel = probe->address ^ round;
    const uint8_t byte = (uint8_t)((probe->address / SCENE_PAGE_SIZE) + round);
    page[0] = sentinel;
    *(volatile uint64_t *)object = sentinel;
    page[last] = ~sentinel;
    bytes[0] = byte;
    bytes[BLOCK_SIZE - 1U] = (uint8_t)~byte;
    probe->frame = frame;
    probe->backing = backing;
    probe->block = (uintptr_t)block;
    probe->object = (uintptr_t)object;
    probe->published = round;
    struct memory_probe *peer = probe->peer;
    if (!wait_for_peer(peer, &peer->published, round) ||
        contains_frame(frame, peer->frame) || contains_frame(peer->frame, frame) ||
        contains_frame(frame, peer->backing) || contains_frame(peer->frame, backing) ||
        backing == peer->backing ||
        probe->object == peer->object || *(volatile uint64_t *)object != sentinel ||
        (probe->block < peer->block + BLOCK_SIZE && peer->block < probe->block + BLOCK_SIZE) ||
        page[0] != sentinel || page[last] != ~sentinel ||
        bytes[0] != byte || bytes[BLOCK_SIZE - 1U] != (uint8_t)~byte) {
        return false;
    }
    probe->checked = round;
    if (!wait_for_peer(peer, &peer->checked, round)) {
        return false;
    }
    uint64_t removed;
    return scene_paging_unmap(probe->address, &removed) && removed == backing &&
        !scene_paging_translate(probe->address, &removed) &&
        scene_physical_free(backing) && scene_physical_free_contiguous(frame, EXTENT_PAGES) &&
        scene_slab_free(&shared, object) && scene_heap_free(block) &&
        scene_arch_interrupts_enabled() &&
        scene_thread_preempt_depth() == 0;
}

static void memory_worker(void *context) {
    struct memory_probe *probe = context;
    for (size_t round = 1; round <= MEMORY_ROUNDS; ++round) {
        if (!round_trip(probe, round)) {
            probe->failed = true;
            return;
        }
    }
    probe->complete = true;
}

static bool check_nested_access(void) {
    if (!scene_thread_preempt_disable()) {
        return false;
    }
    uint64_t frame;
    uint64_t removed;
    const bool nested = scene_physical_allocate(&frame) &&
        scene_paging_map(SCRATCH_BASE, frame, SCENE_PAGE_WRITABLE) &&
        scene_paging_unmap(SCRATCH_BASE, &removed) && removed == frame &&
        scene_physical_free(frame) && !scene_physical_free(frame) &&
        !scene_heap_free(0) && scene_heap_allocate(1U, 3U) == 0 &&
        scene_thread_preempt_depth() == 1U && scene_arch_interrupts_enabled();
    return scene_thread_preempt_enable() && nested && scene_thread_preempt_depth() == 0;
}

bool scene_preempt_memory_self_test(void) {
    const uint64_t free_before = scene_physical_free_pages();
    const size_t tables = scene_paging_owned_table_count();
    const size_t committed = scene_heap_committed_pages();
    const size_t allocated = scene_heap_allocated_bytes();
    struct memory_probe probes[2];
    scene_thread_id ids[2];
    if (!check_nested_access()) {
        return false;
    }
    for (size_t i = 0; i < 2U; ++i) {
        struct memory_probe *probe = &probes[i];
        probe->peer = &probes[1U - i];
        probe->address = SCRATCH_BASE + i * SCENE_PAGE_SIZE;
        probe->published = 0;
        probe->checked = 0;
        probe->failed = false;
        probe->complete = false;
        if (!scene_thread_create(memory_worker, probe, &ids[i])) {
            return false;
        }
    }
    const uint64_t start = scene_clock_monotonic_ns();
    for (;;) {
        struct scene_thread_info first;
        struct scene_thread_info second;
        if (scene_thread_idle_once() == SCENE_IDLE_INVALID ||
            !scene_thread_get_info(ids[0], &first) ||
            !scene_thread_get_info(ids[1], &second) || probes[0].failed || probes[1].failed ||
            scene_clock_monotonic_ns() - start > UINT64_C(3000000000)) {
            return false;
        }
        if (first.state == SCENE_THREAD_EXITED && second.state == SCENE_THREAD_EXITED) {
            break;
        }
    }
    if (!probes[0].complete || !probes[1].complete ||
        !scene_thread_reap(ids[0]) || !scene_thread_reap(ids[1]) ||
        scene_heap_allocated_bytes() != allocated ||
        scene_paging_owned_table_count() != tables ||
        scene_heap_committed_pages() != committed ||
        scene_physical_free_pages() != free_before) {
        return false;
    }
    scene_log_u64("Preemptible memory rounds per worker: ", MEMORY_ROUNDS);
    scene_log_line("Preemptible physical pages, mappings and heap: verified");
    scene_log_line("Preemptible shared slab cache: verified");
    return true;
}
