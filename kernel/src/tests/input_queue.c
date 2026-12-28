#include "thread_wait.h"

#include <scene/arch.h>
#include <scene/heap.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/thread.h>
#include <scene/timer.h>

#define INITIAL SCENE_INPUT_QUEUE_CAPACITY
#define MAXIMUM SCENE_INPUT_MAX_CAPACITY

static size_t sent;
static size_t received;
static uint64_t sequence;
static size_t gap_at = SIZE_MAX;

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
        if (!scene_input_pop(&event) || event.sequence == 0 || event.gap != (received == gap_at) ||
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
        emit() || scene_input_pending() != MAXIMUM || scene_input_dropped() != 1U) {
        return false;
    }
    gap_at = sent;
    if (!consume(2U) || !fill(2U) || !consume(MAXIMUM) || sent != received) {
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

struct read_probe {
    scene_input_subscription handle;
    enum scene_wait_result result;
    struct scene_input_event event;
    bool timed_out;
};

static void wait_for_copy(void *context) {
    struct read_probe *probe = context;
    probe->event.sequence = UINT64_MAX;
    probe->timed_out = scene_input_read_until(probe->handle, &probe->event, 0)
        == SCENE_WAIT_TIMED_OUT && probe->event.sequence == UINT64_MAX;
    probe->result = scene_input_read_until(probe->handle, &probe->event, SCENE_WAIT_FOREVER);
}

static bool subscribers(void) {
    const size_t bytes = scene_heap_allocated_bytes();
    struct scene_input_event event = {.sequence = UINT64_MAX};
    struct scene_input_backlog info;
    if (scene_input_subscribe(0, 1) || scene_input_subscribe(4U, 1) ||
        scene_input_subscribe(SCENE_INPUT_KEYS, 0) ||
        scene_input_subscribe(SCENE_INPUT_KEYS, MAXIMUM + 1U) ||
        scene_input_subscribe(SCENE_INPUT_ALL, SIZE_MAX) || scene_input_unsubscribe(0) ||
        scene_input_read(0, &event) || event.sequence != UINT64_MAX ||
        scene_input_read_until(0, &event, 0) != SCENE_WAIT_INVALID) {
        return false;
    }
    scene_input_subscription ids[SCENE_INPUT_SUBSCRIBERS];
    for (size_t i = 0; i < SCENE_INPUT_SUBSCRIBERS; ++i) {
        ids[i] = scene_input_subscribe(SCENE_INPUT_KEYS, 1);
        if (!ids[i] || !scene_input_backlog(ids[i], &info) || info.capacity != 1U ||
            info.pending || info.dropped) {
            return false;
        }
    }
    const size_t used = scene_heap_allocated_bytes();
    if (scene_input_subscribe(SCENE_INPUT_KEYS, 2) || scene_heap_allocated_bytes() != used) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const bool rejected = !scene_input_unsubscribe(ids[0]) &&
        !scene_input_subscribe(SCENE_INPUT_KEYS, 1) && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    if (!rejected) {
        return false;
    }
    struct read_probe probes[3] = {0};
    scene_thread_id threads[3];
    for (size_t i = 0; i < 3U; ++i) {
        probes[i].handle = ids[0];
        if (!scene_thread_create(wait_for_copy, &probes[i], &threads[i])) {
            return false;
        }
    }
    /* One waiter is cancelled by ID, one notified by input, one still asleep
     * at close. Reuse the slot and publish again before any of them resume. */
    const struct scene_key_event key = {.code = SCENE_KEY_F, .pressed = true};
    if (!scene_thread_yield() || !scene_thread_cancel_wait(threads[0]) ||
        !scene_input_push_key(&key) || !scene_input_pop(&event) ||
        !scene_input_unsubscribe(ids[0]) || scene_input_unsubscribe(ids[0])) {
        return false;
    }
    const scene_input_subscription fresh = scene_input_subscribe(SCENE_INPUT_ALL, 1);
    if (!fresh || fresh == ids[0] || !scene_input_push_key(&key) || !scene_input_pop(&event) ||
        !scene_thread_yield() || scene_input_read(ids[0], &event) ||
        scene_input_backlog(ids[0], &info) || !scene_input_backlog(fresh, &info) ||
        info.pending != 1U || info.dropped || !scene_input_unsubscribe(fresh)) {
        return false;
    }
    for (size_t i = 0; i < 3U; ++i) {
        if (!scene_thread_reap(threads[i]) || !probes[i].timed_out ||
            probes[i].result != SCENE_WAIT_CANCELLED || probes[i].event.sequence != UINT64_MAX) {
            return false;
        }
    }
    for (size_t i = 1; i < SCENE_INPUT_SUBSCRIBERS; ++i) {
        if (!scene_input_backlog(ids[i], &info) || info.pending != 1U || info.dropped != 1U ||
            !scene_input_unsubscribe(ids[i])) {
            return false;
        }
    }
    return scene_heap_allocated_bytes() == bytes && scene_thread_count() == 1U;
}

static bool independent_delivery(void) {
    struct scene_input_event event;
    struct scene_input_backlog info;
    const struct scene_key_event key = {.code = SCENE_KEY_Z, .pressed = true};
    if (!fill(INITIAL)) {
        return false;
    }
    const scene_input_subscription reader = scene_input_subscribe(SCENE_INPUT_KEYS, 1);
    if (!reader || scene_input_push_key(&key) || scene_input_dropped() != 2U ||
        !scene_input_read(reader, &event) || event.type != SCENE_INPUT_EVENT_KEY ||
        event.key.code != key.code || event.gap || !consume(INITIAL) || event.sequence != sequence + 1U ||
        !scene_input_push_key(&key) || !scene_input_pop(&event) ||
        event.sequence != sequence + 2U || !event.gap || !scene_input_backlog(reader, &info) ||
        info.dropped || info.pending != 1U || !scene_input_unsubscribe(reader)) {
        return false;
    }
    return scene_input_pending() == 0 && scene_input_trim();
}

static bool memory_ops(void) {
    uint8_t data[35];
    const char text[] = "key:42 pointer:1";
    const size_t n = sizeof(text);
    return memset(data, 0x1aa, sizeof(data)) == data &&
        memset(data, 0, 0) == data && data[0] == 0xaa &&
        memcpy(data + 1, text, n) == data + 1 && data[1 + n] == 0xaa &&
        memcmp(data + 1, text, n) == 0 && memcmp(data, text, 1) > 0 &&
        memmove(data + 4, data + 1, n) == data + 4 && memcmp(data + 4, text, n) == 0 &&
        memmove(data + 1, data + 4, n) == data + 1 && memcmp(data + 1, text, n) == 0 &&
        data[0] == 0xaa && data[4 + n] == 0xaa;
}

bool scene_input_queue_self_test(void) {
    const size_t bytes = scene_heap_allocated_bytes();
    const size_t pages = scene_heap_committed_pages();
    const size_t tables = scene_paging_owned_table_count();
    const uint64_t frames = scene_physical_free_pages();
    if (!memory_ops()) {
        return false;
    }
    scene_log_line("Freestanding byte operations and overlap: verified");
    if (!subscribers()) {
        return false;
    }
    scene_log_line("Input subscriber deadlines, closure and reuse: verified");
    if (!growth() || scene_heap_allocated_bytes() != bytes) {
        return false;
    }
    scene_log_line("Input reserve rollback and FIFO growth: verified");
    if (!overflow() || scene_heap_allocated_bytes() != bytes || scene_heap_committed_pages() != pages ||
        scene_paging_owned_table_count() != tables || scene_physical_free_pages() != frames) {
        return false;
    }
    scene_log_line("Input bounded overflow and quiet reclamation: verified");
    if (!independent_delivery() || scene_heap_allocated_bytes() != bytes ||
        scene_heap_committed_pages() != pages || scene_paging_owned_table_count() != tables ||
        scene_physical_free_pages() != frames) {
        return false;
    }
    scene_log_line("Input subscriber delivery under primary overflow: verified");
    return true;
}
