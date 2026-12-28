#include "thread_idle.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/log.h>
#include <scene/thread.h>
#include <scene/timer.h>
#include <scene/timer_queue.h>

struct idle_probe {
    struct scene_wait_queue queue;
    uint64_t deadline;
    enum scene_wait_result result;
    bool ready;
    bool failed;
};

static bool is_ready(void *context) {
    const struct idle_probe *probe = context;
    return probe->ready;
}

static void worker(void *context) {
    struct idle_probe *probe = context;
    if (scene_thread_idle_once() != SCENE_IDLE_INVALID || !scene_arch_interrupts_enabled()) {
        probe->failed = true;
        return;
    }
    probe->result = scene_thread_wait_until(&probe->queue, is_ready, probe, probe->deadline);
    if (!scene_arch_interrupts_enabled()) {
        probe->failed = true;
    }
}

static bool start_wait(struct idle_probe *probe, scene_thread_id *id) {
    return scene_thread_create(worker, probe, id) &&
        scene_thread_idle_once() == SCENE_IDLE_ACTIVE && scene_arch_interrupts_enabled() &&
        !probe->failed && scene_wait_queue_pending(&probe->queue) == 1U;
}

static bool finish_wait(struct idle_probe *probe, scene_thread_id id,
        enum scene_wait_result expected) {
    const uint64_t start = scene_timer_ticks();
    size_t wakes = 0;
    size_t passes = 0;
    while (probe->result == SCENE_WAIT_INVALID) {
        const enum scene_idle_result result = scene_thread_idle_once();
        /* In a quiet QEMU guest this needs a few PIT ticks. Catch a broken
         * wait that returns immediately, even if wall time still advances. */
        ++passes;
        if (result == SCENE_IDLE_INVALID || !scene_arch_interrupts_enabled() ||
            probe->failed || passes > 256U || scene_timer_ticks() - start > 150U) {
            return false;
        }
        if (result == SCENE_IDLE_WOKE) {
            ++wakes;
        }
    }
    return wakes != 0 && scene_timer_ticks() != start && probe->result == expected &&
        scene_clock_monotonic_ns() >= probe->deadline && scene_thread_reap(id) &&
        scene_wait_queue_pending(&probe->queue) == 0 && scene_timer_pending() == 0;
}

static void notify_worker(void *context) {
    struct idle_probe *probe = context;
    probe->ready = true;
    if (!scene_arch_interrupts_enabled() || scene_thread_current() != 1U ||
        scene_thread_idle_once() != SCENE_IDLE_INVALID ||
        !scene_wait_queue_wake_one(&probe->queue) || probe->result != SCENE_WAIT_INVALID) {
        probe->failed = true;
    }
}

struct rearm_probe {
    size_t calls;
    size_t seen;
    bool failed;
};

static void rearm(void *context) {
    struct rearm_probe *probe = context;
    scene_timer_id timer;
    ++probe->calls;
    if (probe->calls <= SCENE_TIMER_DISPATCH_BUDGET &&
        !scene_timer_schedule_at(0, rearm, probe, &timer)) {
        probe->failed = true;
    }
}

static void observe_callbacks(void *context) {
    struct rearm_probe *probe = context;
    probe->seen = probe->calls;
}

static bool verify_budget(void) {
    struct rearm_probe probe = {0};
    scene_thread_id worker_id;
    scene_timer_id timer;
    return scene_thread_create(observe_callbacks, &probe, &worker_id) &&
        scene_timer_schedule_at(0, rearm, &probe, &timer) &&
        scene_timer_run_due_limit(0) == 0 && scene_timer_due() &&
        scene_thread_idle_once() == SCENE_IDLE_ACTIVE &&
        probe.seen == SCENE_TIMER_DISPATCH_BUDGET && !probe.failed &&
        scene_thread_reap(worker_id) && scene_timer_due() && scene_timer_pending() == 1U &&
        scene_thread_idle_once() == SCENE_IDLE_ACTIVE &&
        probe.calls == SCENE_TIMER_DISPATCH_BUDGET + 1U && !scene_timer_due() &&
        scene_timer_pending() == 0;
}

bool scene_thread_idle_self_test(void) {
    const uint64_t state = scene_arch_interrupts_save();
    const bool rejected = scene_thread_idle_once() == SCENE_IDLE_INVALID &&
        !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    struct idle_probe probe = {.deadline = scene_clock_monotonic_ns() + UINT64_C(80000000)};
    scene_thread_id id;
    if (!rejected || !start_wait(&probe, &id)) {
        return false;
    }
    scene_log_line("Idle bootstrap context and ready dispatch: verified");
    if (!finish_wait(&probe, id, SCENE_WAIT_TIMED_OUT)) {
        return false;
    }
    scene_log_line("Idle interrupt wait and deadline expiry: verified");
    probe.deadline = SCENE_WAIT_FOREVER;
    probe.result = SCENE_WAIT_INVALID;
    if (!start_wait(&probe, &id)) {
        return false;
    }
    /* The worker has already copied FOREVER. Now time its notification. */
    probe.deadline = scene_clock_monotonic_ns() + UINT64_C(40000000);
    scene_timer_id timer;
    if (!scene_timer_schedule_at(probe.deadline, notify_worker, &probe, &timer) ||
        !finish_wait(&probe, id, SCENE_WAIT_SATISFIED) || !verify_budget()) {
        return false;
    }
    scene_log_line("Idle timer callback wake and bounded dispatch: verified");
    return scene_timer_queue_self_test() && scene_thread_count() == 1U &&
        scene_arch_interrupts_enabled();
}
