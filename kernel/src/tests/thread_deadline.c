#include "thread_wait.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/thread.h>
#include <scene/timer.h>
#include <scene/timer_queue.h>

struct deadline_probe {
    struct scene_wait_queue *queue;
    scene_thread_id id;
    uint64_t deadline;
    enum scene_wait_result result;
    size_t checks;
    bool ready;
    bool failed;
};

static bool acquire(void *context) {
    struct deadline_probe *probe = context;
    ++probe->checks;
    if (scene_arch_interrupts_enabled()) {
        probe->failed = true;
    }
    return probe->ready;
}

static void deadline_worker(void *context) {
    struct deadline_probe *probe = context;
    const uint64_t state = scene_arch_interrupts_save();
    const bool rejected = scene_thread_wait_until(probe->queue, acquire, probe, 0)
        == SCENE_WAIT_INVALID && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    if (!rejected || probe->checks != 0) {
        probe->failed = true;
        return;
    }
    probe->result = scene_thread_wait_until(probe->queue, acquire, probe, probe->deadline);
    if (!scene_arch_interrupts_enabled()) {
        probe->failed = true;
    }
}

static bool launch(struct deadline_probe *probe, struct scene_wait_queue *queue,
        uint64_t deadline, bool ready) {
    probe->queue = queue;
    probe->deadline = deadline;
    probe->ready = ready;
    probe->result = SCENE_WAIT_INVALID;
    probe->checks = 0;
    probe->failed = false;
    return scene_thread_create(deadline_worker, probe, &probe->id);
}

static bool finish(struct deadline_probe *probe, enum scene_wait_result expected,
        size_t checks) {
    return !probe->failed && probe->result == expected && probe->checks == checks &&
        !scene_thread_cancel_wait(probe->id) && scene_thread_reap(probe->id);
}

/* Leave bootstrap running past the deadline without scheduling. This makes
 * wake vs timeout arbitration deterministic even on a slow emulator. */
static bool cross_deadline(uint64_t deadline) {
    const uint64_t start = scene_timer_ticks();
    while (scene_clock_monotonic_ns() < deadline) {
        if (scene_timer_ticks() - start > 100U) {
            return false;
        }
    }
    return true;
}

static bool verify_deadlines(void) {
    struct scene_wait_queue queue = {0};
    struct deadline_probe probes[4];
    if (!launch(&probes[0], &queue, 0, true) ||
        scene_thread_wait_until(&queue, acquire, &probes[0], 0) != SCENE_WAIT_INVALID ||
        !launch(&probes[1], &queue, 0, false) ||
        !scene_thread_yield() || !finish(&probes[0], SCENE_WAIT_SATISFIED, 1) ||
        !finish(&probes[1], SCENE_WAIT_TIMED_OUT, 1) || scene_wait_queue_pending(&queue) != 0) {
        return false;
    }
    const uint64_t deadline = scene_clock_monotonic_ns() + UINT64_C(80000000);
    if (!launch(&probes[0], &queue, deadline, false) ||
        !launch(&probes[1], &queue, SCENE_WAIT_FOREVER, false) ||
        !launch(&probes[2], &queue, deadline, false) ||
        !launch(&probes[3], &queue, SCENE_WAIT_FOREVER, false) ||
        !scene_thread_yield() || scene_wait_queue_pending(&queue) != 4U ||
        !cross_deadline(deadline)) {
        return false;
    }
    /* A late notify must skip both expired waiters, even with true predicates. */
    for (size_t index = 0; index < 4U; ++index) {
        probes[index].ready = true;
    }
    if (!scene_wait_queue_wake_one(&queue) || scene_wait_queue_pending(&queue) != 1U ||
        !scene_thread_yield() || !finish(&probes[0], SCENE_WAIT_TIMED_OUT, 1) ||
        !finish(&probes[1], SCENE_WAIT_SATISFIED, 2) ||
        !finish(&probes[2], SCENE_WAIT_TIMED_OUT, 1) ||
        scene_wait_queue_wake_all(&queue) != 1U || !scene_thread_yield() ||
        !finish(&probes[3], SCENE_WAIT_SATISFIED, 2)) {
        return false;
    }
    /* A spurious wake must not turn a finite wait into an infinite one. */
    const uint64_t retry = scene_clock_monotonic_ns() + UINT64_C(80000000);
    return launch(&probes[0], &queue, retry, false) && scene_thread_yield() &&
        scene_wait_queue_wake_one(&queue) && scene_thread_yield() &&
        scene_wait_queue_pending(&queue) == 1U && cross_deadline(retry) &&
        scene_thread_yield() && finish(&probes[0], SCENE_WAIT_TIMED_OUT, 2) &&
        queue.head == 0 && queue.tail == 0 && scene_timer_pending() == 0;
}

static bool verify_cancellation(void) {
    struct scene_wait_queue queue = {0};
    struct deadline_probe probes[4];
    for (size_t index = 0; index < 4U; ++index) {
        if (!launch(&probes[index], &queue, SCENE_WAIT_FOREVER, false) ||
            scene_thread_cancel_wait(probes[index].id)) {
            return false;
        }
    }
    if (scene_thread_cancel_wait(0) || scene_thread_cancel_wait(scene_thread_current()) ||
        !scene_thread_yield() || scene_wait_queue_pending(&queue) != 4U) {
        return false;
    }
    const scene_thread_id retired = probes[0].id;
    const uint64_t state = scene_arch_interrupts_save();
    const bool cancelled = scene_thread_cancel_wait(probes[1].id) &&
        !scene_thread_cancel_wait(probes[1].id) && scene_wait_queue_pending(&queue) == 3U &&
        scene_thread_cancel_wait(probes[3].id) && scene_wait_queue_pending(&queue) == 2U &&
        scene_thread_cancel_wait(retired) && scene_wait_queue_pending(&queue) == 1U &&
        !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    probes[2].ready = true;
    if (!cancelled || !scene_wait_queue_wake_one(&queue) ||
        scene_thread_cancel_wait(probes[2].id) || !scene_thread_yield() ||
        !finish(&probes[0], SCENE_WAIT_CANCELLED, 1) ||
        !finish(&probes[1], SCENE_WAIT_CANCELLED, 1) ||
        !finish(&probes[2], SCENE_WAIT_SATISFIED, 2) ||
        !finish(&probes[3], SCENE_WAIT_CANCELLED, 1)) {
        return false;
    }
    const uint64_t deadline = scene_clock_monotonic_ns() + UINT64_C(80000000);
    return launch(&probes[0], &queue, deadline, false) && scene_thread_yield() &&
        !scene_thread_cancel_wait(retired) && scene_wait_queue_pending(&queue) == 1U &&
        cross_deadline(deadline) && !scene_thread_cancel_wait(probes[0].id) &&
        !scene_wait_queue_wake_one(&queue) && scene_thread_yield() &&
        finish(&probes[0], SCENE_WAIT_TIMED_OUT, 1) && queue.head == 0 && queue.tail == 0;
}

static void input_worker(void *context) {
    bool *complete = context;
    struct scene_input_event event = {.sequence = UINT64_MAX};
    const uint64_t deadline = scene_clock_monotonic_ns() + UINT64_C(2000000000);
    *complete = scene_input_wait_until(0, 0) == SCENE_WAIT_INVALID &&
        scene_input_wait_until(&event, 0) == SCENE_WAIT_TIMED_OUT &&
        event.sequence == UINT64_MAX &&
        scene_input_wait_until(&event, deadline) == SCENE_WAIT_CANCELLED &&
        event.sequence == UINT64_MAX &&
        scene_input_wait_until(&event, 0) == SCENE_WAIT_SATISFIED &&
        event.type == SCENE_INPUT_EVENT_POINTER && event.pointer.delta_x == 9;
}

static bool verify_late_input(void) {
    bool complete = false;
    scene_thread_id id;
    if (!scene_thread_create(input_worker, &complete, &id) ||
        !scene_thread_yield() || !scene_thread_cancel_wait(id)) {
        return false;
    }
    const struct scene_pointer_event late = {.delta_x = 9};
    const uint64_t state = scene_arch_interrupts_save();
    const bool sent = scene_input_push_pointer(&late);
    scene_arch_interrupts_restore(state);
    return sent && scene_thread_yield() && complete && scene_thread_reap(id) &&
        scene_input_pending() == 0 && scene_input_dropped() == 0;
}

bool scene_thread_deadline_self_test(void) {
    if (!verify_deadlines()) {
        return false;
    }
    scene_log_line("Wait deadlines and FIFO across expiry: verified");
    if (!verify_cancellation()) {
        return false;
    }
    scene_log_line("Wait cancellation and slot reuse: verified");
    if (!verify_late_input() || scene_thread_count() != 1U) {
        return false;
    }
    scene_log_line("Input timeout and cancellation preserve events: verified");
    return true;
}
