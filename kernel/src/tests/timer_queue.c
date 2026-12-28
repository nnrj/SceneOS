#include "thread_idle.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/thread.h>
#include <scene/timer.h>
#include <scene/timer_queue.h>

#define INITIAL SCENE_TIMER_INITIAL_CAPACITY
#define ITEMS 1025U
#define GROUPS 17U
static scene_timer_id ids[ITEMS];
static size_t seen[ITEMS];
static size_t calls;

static void record(void *context) {
    if (!scene_arch_interrupts_enabled() || calls == ITEMS) {
        scene_panic("Invalid software timer callback");
    }
    seen[calls++] = (size_t)((scene_timer_id *)context - ids);
}

static bool schedule(size_t index, uint64_t deadline) {
    return scene_timer_schedule_at(deadline, record, &ids[index], &ids[index]);
}

static bool reserve(void) {
    scene_timer_id untouched = UINT64_MAX;
    if (scene_timer_pending() != 0 || scene_timer_capacity() != INITIAL ||
        scene_timer_schedule_at(0, 0, ids, &untouched) ||
        scene_timer_schedule_after(UINT64_MAX, record, ids, &untouched) ||
        scene_timer_schedule_at(0, record, ids, 0) || untouched != UINT64_MAX) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    bool ok = true;
    for (size_t i = 0; i < INITIAL; ++i) {
        ok = ok && schedule(i, INITIAL - i);
    }
    ok = ok && !scene_timer_schedule_at(0, record, ids, &untouched) &&
        scene_timer_run_due() == 0 && calls == 0 && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    if (!ok || untouched != UINT64_MAX || scene_timer_pending() != INITIAL ||
        scene_timer_capacity() != INITIAL || scene_heap_allocated_bytes() != 0) {
        return false;
    }

    /* Back the next heap page with a real conflicting mapping. Leave too
     * little committed space to fit the first dynamic segment. */
    const size_t end = SCENE_HEAP_INITIAL_PAGES * SCENE_PAGE_SIZE;
    const uint64_t conflict = SCENE_HEAP_BASE + end;
    void *filler = scene_heap_allocate(end - 128U, 8U);
    if (!filler || !scene_paging_map_new(conflict, SCENE_PAGE_WRITABLE)) {
        return false;
    }
    const size_t before = scene_heap_allocated_bytes();
    uint64_t frame;
    uint64_t first;
    if (scene_timer_schedule_at(0, record, ids, &untouched) || untouched != UINT64_MAX ||
        scene_heap_allocated_bytes() != before || scene_timer_pending() != INITIAL ||
        scene_timer_capacity() != INITIAL || !scene_timer_next_deadline(&first) ||
        first != 1U || !scene_paging_unmap(conflict, &frame) ||
        !scene_physical_free(frame) || !scene_heap_free(filler) ||
        !schedule(INITIAL, 0) || scene_timer_capacity() != 2U * INITIAL) {
        return false;
    }
    const scene_timer_id stale = ids[INITIAL];
    const uint64_t disabled = scene_arch_interrupts_save();
    ok = scene_timer_cancel(stale) && scene_timer_capacity() == 2U * INITIAL &&
        !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(disabled);
    if (!ok || scene_timer_run_due_limit(0) != 0 || scene_timer_capacity() != INITIAL ||
        !schedule(INITIAL, 0) || scene_timer_cancel(stale) ||
        scene_timer_run_due() != INITIAL + 1U || calls != INITIAL + 1U) {
        return false;
    }
    for (size_t i = 0; i <= INITIAL; ++i) {
        if (seen[i] != INITIAL - i) {
            return false;
        }
    }
    return scene_timer_capacity() == INITIAL && scene_timer_pending() == 0;
}

static void replace_pending(void *context) {
    scene_timer_id *original = context;
    const scene_timer_id stale = *original;
    if (scene_timer_pending() != INITIAL || !scene_timer_cancel(stale) ||
        !schedule(INITIAL, 0) || scene_timer_cancel(stale)) {
        scene_panic("Timer replacement from callback failed");
    }
}

static bool replace_during_dispatch(void) {
    calls = 0;
    scene_timer_id first;
    if (!scene_timer_schedule_at(0, replace_pending, &ids[INITIAL], &first)) {
        return false;
    }
    for (size_t i = 1; i <= INITIAL; ++i) {
        if (!schedule(i, UINT64_MAX)) {
            return false;
        }
    }
    if (scene_timer_run_due_limit(2) != 2U || calls != 1U || seen[0] != INITIAL ||
        scene_timer_cancel(first) || scene_timer_due()) {
        return false;
    }
    for (size_t i = 1; i < INITIAL; ++i) {
        if (!scene_timer_cancel(ids[i])) {
            return false;
        }
    }
    return scene_timer_pending() == 0 && scene_timer_capacity() == INITIAL;
}

static bool order_and_cancel(void) {
    calls = 0;
    for (size_t i = 0; i < ITEMS; ++i) {
        if (!schedule(i, (ITEMS - i) % GROUPS) || (i != 0 && ids[i] <= ids[i - 1U])) {
            return false;
        }
    }
    if (scene_timer_capacity() < ITEMS || scene_timer_cancel(UINT64_MAX) ||
        scene_timer_cancel(0)) {
        return false;
    }
    size_t remaining = ITEMS;
    for (size_t i = 3; i < ITEMS; i += 5U) {
        if (!scene_timer_cancel(ids[i]) || scene_timer_cancel(ids[i])) {
            return false;
        }
        --remaining;
    }
    if (scene_timer_pending() != remaining || scene_thread_idle_once() != SCENE_IDLE_ACTIVE ||
        calls != SCENE_TIMER_DISPATCH_BUDGET ||
        scene_timer_run_due() != remaining - SCENE_TIMER_DISPATCH_BUDGET ||
        calls != remaining) {
        return false;
    }
    size_t pos = 0;
    for (size_t d = 0; d < GROUPS; ++d) {
        for (size_t i = 0; i < ITEMS; ++i) {
            if ((ITEMS - i) % GROUPS == d && i % 5U != 3U && seen[pos++] != i) {
                return false;
            }
        }
    }
    return pos == calls && scene_timer_pending() == 0 && scene_timer_capacity() == INITIAL;
}

struct producer {
    size_t first;
    volatile bool ready;
    volatile bool release;
    bool complete;
};

static void produce(void *context) {
    struct producer *p = context;
    for (size_t i = p->first; i < ITEMS; i += 2U) {
        if (!schedule(i, UINT64_MAX)) {
            return;
        }
    }
    p->ready = true;
    /* Require a timer interrupt to get bootstrap back. Both workers retain
     * outstanding IDs while the other's segments are allocated and freed. */
    while (!p->release) {
        scene_arch_cpu_relax();
    }
    for (size_t i = p->first; i < ITEMS; i += 2U) {
        if (!scene_timer_cancel(ids[i])) {
            return;
        }
    }
    p->complete = scene_thread_preempt_depth() == 0 && scene_arch_interrupts_enabled();
}

static bool preempt(void) {
    struct producer a = {0};
    struct producer b = {.first = 1U};
    scene_thread_id first;
    scene_thread_id second;
    if (!scene_thread_preemption_start(1U) || !scene_thread_create(produce, &a, &first) ||
        !scene_thread_create(produce, &b, &second)) {
        return false;
    }
    const uint64_t start = scene_timer_ticks();
    while (!a.ready || !b.ready) {
        if (!scene_thread_yield() || scene_timer_ticks() - start > 250U) {
            return false;
        }
    }
    struct scene_preemption_info info;
    if (scene_timer_pending() != ITEMS || !scene_thread_preemption_get_info(&info) ||
        info.timer_switches < 2U) {
        return false;
    }
    a.release = true;
    b.release = true;
    for (;;) {
        struct scene_thread_info left;
        struct scene_thread_info right;
        if (!scene_thread_yield() || !scene_thread_get_info(first, &left) ||
            !scene_thread_get_info(second, &right) || scene_timer_ticks() - start > 500U) {
            return false;
        }
        if (left.state == SCENE_THREAD_EXITED && right.state == SCENE_THREAD_EXITED) {
            break;
        }
    }
    return a.complete && b.complete && scene_thread_reap(first) && scene_thread_reap(second) &&
        scene_thread_preemption_stop() && scene_timer_pending() == 0 &&
        scene_timer_capacity() == INITIAL;
}

bool scene_timer_queue_self_test(void) {
    const size_t pages = scene_heap_committed_pages();
    const size_t tables = scene_paging_owned_table_count();
    const uint64_t frames = scene_physical_free_pages();
    if (!reserve()) {
        return false;
    }
    scene_log_line("Timer growth failure and IRQ reserve: verified");
    if (!replace_during_dispatch() || !order_and_cancel() || scene_heap_allocated_bytes() != 0 ||
        scene_heap_committed_pages() != pages) {
        return false;
    }
    scene_log_line("Timer cancellation, ordering and segment reclamation: verified");
    if (!preempt() || scene_heap_allocated_bytes() != 0 || scene_heap_committed_pages() != pages ||
        scene_paging_owned_table_count() != tables || scene_physical_free_pages() != frames ||
        scene_thread_preempt_depth() != 0 || !scene_arch_interrupts_enabled()) {
        return false;
    }
    scene_log_line("Timer growth under preemption: verified");
    return true;
}
