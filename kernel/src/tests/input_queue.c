#include "thread_wait.h"

#include <scene/arch.h>
#include <scene/heap.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/thread.h>
#include <scene/timer.h>

#define INITIAL SCENE_INPUT_QUEUE_CAPACITY
#define MAXIMUM SCENE_INPUT_MAX_CAPACITY

static size_t sent;
static size_t received;
static uint64_t sequence;

static bool emit(void) {
    const struct scene_key_event key = {.code = SCENE_KEY_D, .pressed = true};
    const struct scene_pointer_event pointer = {.delta_x = (int32_t)sent + 1};
    const bool queued = (sent & 1U) == 0
        ? scene_input_push_key(&key) : scene_input_push_pointer(&pointer);
    if (queued) {
        ++sent;
    }
    return queued;
}

static bool consume(size_t count) {
    for (size_t i = 0; i < count; ++i) {
        struct scene_input_event event;
        if (!scene_input_pop(&event) || event.sequence == 0 ||
            (received != 0 && event.sequence != sequence + 1U)) {
            return false;
        }
        sequence = event.sequence;
        if ((received & 1U) == 0) {
            if (event.type != SCENE_INPUT_EVENT_KEY || event.key.code != SCENE_KEY_D ||
                !event.key.pressed) {
                return false;
            }
        } else if (event.type != SCENE_INPUT_EVENT_POINTER ||
            event.pointer.delta_x != (int32_t)received + 1) {
            return false;
        }
        ++received;
    }
    return scene_input_pending() == sent - received;
}

static bool fill(size_t count) {
    const uint64_t state = scene_arch_interrupts_save();
    bool ok = true;
    for (size_t i = 0; i < count; ++i) {
        if (!emit()) {
            ok = false;
            break;
        }
    }
    ok = ok && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    return ok;
}

static bool growth(void) {
    if (scene_input_pending() != 0 || scene_input_capacity() != INITIAL ||
        !fill(INITIAL) || !consume(19U) || !fill(19U)) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    scene_input_maintain();
    const bool valid = !scene_input_reserve(2U * INITIAL) &&
        !scene_input_trim() && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    if (!valid || scene_input_capacity() != INITIAL || scene_input_trim() ||
        scene_input_reserve(MAXIMUM + 1U) || scene_input_reserve(SIZE_MAX)) {
        return false;
    }
    /* Allow several private blocks before a conflicting page forces a full
     * rollback. No published event or free slot may refer to those blocks. */
    const uint64_t conflict = SCENE_HEAP_BASE + (SCENE_HEAP_INITIAL_PAGES + 1U) * SCENE_PAGE_SIZE;
    if (!scene_paging_map_new(conflict, SCENE_PAGE_WRITABLE)) {
        return false;
    }
    const size_t bytes = scene_heap_allocated_bytes();
    const uint64_t frames = scene_physical_free_pages();
    uint64_t frame;
    if (scene_input_reserve(MAXIMUM) || scene_input_capacity() != INITIAL ||
        scene_heap_allocated_bytes() != bytes || scene_physical_free_pages() != frames ||
        !scene_paging_unmap(conflict, &frame) || !scene_physical_free(frame) ||
        scene_input_pending() != INITIAL || !consume(11U)) {
        return false;
    }
    scene_input_maintain();
    if (scene_input_capacity() != 2U * INITIAL || !fill(11U + INITIAL) ||
        !scene_input_reserve(3U * INITIAL + 1U) || scene_input_capacity() != 4U * INITIAL ||
        !consume(INITIAL) || !fill(3U * INITIAL) || !consume(4U * INITIAL) ||
        scene_input_dropped() != 0 || sent != received) {
        return false;
    }
    /* A worker can drain a burst before bootstrap sees it. Retain the peak. */
    scene_input_maintain();
    return scene_input_capacity() == 8U * INITIAL && scene_input_trim() &&
        scene_input_capacity() == INITIAL;
}

static bool overflow(void) {
    for (size_t size = INITIAL; size < MAXIMUM; size *= 2U) {
        if (scene_input_capacity() != size || !fill(size - scene_input_pending())) {
            return false;
        }
        scene_input_maintain();
    }
    if (scene_input_capacity() != MAXIMUM || !fill(MAXIMUM - scene_input_pending()) ||
        emit() || scene_input_pending() != MAXIMUM || scene_input_dropped() != 1U ||
        !consume(1U) || !emit() || !consume(MAXIMUM) || sent != received) {
        return false;
    }
    scene_input_maintain();
    if (scene_input_capacity() != MAXIMUM) {
        return false;
    }
    const uint64_t start = scene_timer_ticks();
    while (scene_input_capacity() != INITIAL) {
        if (scene_timer_ticks() - start > 200U ||
            scene_thread_idle_once() == SCENE_IDLE_INVALID) {
            return false;
        }
        scene_input_maintain();
    }
    return scene_input_pending() == 0 && scene_input_dropped() == 1U &&
        scene_arch_interrupts_enabled() && scene_thread_preempt_depth() == 0;
}

bool scene_input_queue_self_test(void) {
    const size_t bytes = scene_heap_allocated_bytes();
    const size_t pages = scene_heap_committed_pages();
    const size_t tables = scene_paging_owned_table_count();
    const uint64_t frames = scene_physical_free_pages();
    if (!growth() || scene_heap_allocated_bytes() != bytes) {
        return false;
    }
    scene_log_line("Input reserve rollback and FIFO growth: verified");
    if (!overflow() || scene_heap_allocated_bytes() != bytes || scene_heap_committed_pages() != pages ||
        scene_paging_owned_table_count() != tables || scene_physical_free_pages() != frames) {
        return false;
    }
    scene_log_line("Input bounded overflow and quiet reclamation: verified");
    return true;
}
