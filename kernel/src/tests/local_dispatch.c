#include "local_timer.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/local_timer.h>
#include <scene/log.h>
#include <scene/thread.h>
#include <scene/timer.h>
#include <scene/timer_queue.h>

struct dispatch_probe {
    struct scene_wait_queue queue;
    volatile bool started;
    volatile bool stop;
    volatile bool finished;
    uint64_t deadline;
    enum scene_wait_result result;
    uint64_t callback_time;
};

static void spinner(void *context) {
    struct dispatch_probe *probe = context;
    probe->started = true;
    while (!probe->stop) {
        scene_arch_cpu_relax();
    }
    probe->finished = true;
}

static bool never(void *context) {
    (void)context;
    return false;
}

static void sleeper(void *context) {
    struct dispatch_probe *probe = context;
    probe->result = scene_thread_wait_until(&probe->queue, never, 0, probe->deadline);
}

static void callback(void *context) {
    struct dispatch_probe *probe = context;
    if (scene_arch_interrupts_enabled() && scene_thread_current() == 1U) {
        probe->callback_time = scene_clock_monotonic_ns();
    }
}

static bool preempt_without_pit(void) {
    struct dispatch_probe probe = {0};
    struct scene_preemption_info info;
    struct scene_local_timer_info before;
    struct scene_local_timer_info after;
    scene_thread_id id;
    if (!scene_thread_preemption_start(2U) || scene_thread_use_local_timer(false) ||
        !scene_thread_create(spinner, &probe, &id) || !scene_local_timer_get_info(&before)) {
        return false;
    }
    for (size_t i = 0; i < 3U; ++i) {
        if (!scene_thread_yield() || !probe.started || probe.finished) {
            return false;
        }
    }
    if (!scene_thread_preemption_get_info(&info) || info.timer_switches != 3U ||
        !scene_local_timer_get_info(&after) || after.scheduler_ticks - before.scheduler_ticks < 6U ||
        !after.scheduler_owned || after.fallbacks != 0) {
        return false;
    }
    probe.stop = true;
    struct scene_thread_info worker;
    do {
        if (!scene_thread_yield() || !scene_thread_get_info(id, &worker)) {
            return false;
        }
    } while (worker.state != SCENE_THREAD_EXITED);
    return probe.finished && scene_thread_reap(id) && scene_thread_preemption_stop();
}

static bool wake_without_pit(void) {
    struct dispatch_probe probe = {0};
    struct scene_local_timer_info before;
    struct scene_local_timer_info after;
    scene_thread_id id;
    scene_timer_id timer;
    uint64_t next;
    const uint64_t start = scene_clock_monotonic_ns();
    probe.deadline = start + UINT64_C(100000000);
    const uint64_t callback_deadline = start + UINT64_C(40000000);
    if (!scene_local_timer_get_info(&before) || !scene_thread_create(sleeper, &probe, &id) ||
        !scene_thread_yield() || scene_wait_queue_pending(&probe.queue) != 1U ||
        !scene_timer_schedule_at(callback_deadline, callback, &probe, &timer) ||
        !scene_timer_next_deadline(&next) || next != callback_deadline) {
        return false;
    }
    while (probe.result == SCENE_WAIT_INVALID) {
        if (scene_thread_idle_once() == SCENE_IDLE_INVALID ||
            scene_clock_monotonic_ns() - start > UINT64_C(1000000000)) {
            return false;
        }
    }
    return probe.result == SCENE_WAIT_TIMED_OUT && scene_clock_monotonic_ns() >= probe.deadline &&
        probe.callback_time >= callback_deadline && probe.callback_time < probe.deadline &&
        scene_thread_reap(id) && !scene_timer_next_deadline(&next) && next == callback_deadline &&
        scene_local_timer_get_info(&after) && after.idle_wakeups - before.idle_wakeups >= 2U &&
        after.scheduler_owned && after.mode == SCENE_LOCAL_TIMER_PERIODIC;
}

static bool watchdog_preempts(void) {
    struct dispatch_probe probe = {0};
    struct scene_preemption_info info;
    scene_thread_id id;
    if (!scene_thread_preemption_start(1U) || !scene_thread_create(spinner, &probe, &id)) {
        return false;
    }
    scene_arch_local_timer_stop();
    while (scene_thread_uses_local_timer()) {
        if (!scene_thread_yield()) {
            return false;
        }
    }
    if (!probe.started || probe.finished || !scene_thread_preemption_get_info(&info) ||
        info.timer_switches == 0) {
        return false;
    }
    probe.stop = true;
    struct scene_thread_info worker;
    do {
        if (!scene_thread_yield() || !scene_thread_get_info(id, &worker)) {
            return false;
        }
    } while (worker.state != SCENE_THREAD_EXITED);
    return probe.finished && scene_thread_reap(id) && scene_thread_preemption_stop();
}

bool scene_local_dispatch_self_test(void) {
    if (!scene_arch_local_timer_available()) {
        return !scene_thread_use_local_timer(true) && !scene_thread_uses_local_timer();
    }
    if (!scene_thread_use_local_timer(true) || scene_thread_use_local_timer(true) ||
        scene_local_timer_start_one_shot(100U) || scene_local_timer_start_periodic(100U)) {
        return false;
    }
    /* Public stop cannot steal the scheduler's event source. */
    scene_local_timer_stop();
    struct scene_local_timer_info info;
    if (!scene_local_timer_get_info(&info) || !info.scheduler_owned ||
        info.mode != SCENE_LOCAL_TIMER_PERIODIC || !scene_arch_irq_disable(0)) {
        return false;
    }
    /* Allow a previously raised IRQ0 to drain before taking the baseline. */
    const uint64_t start = scene_clock_monotonic_ns();
    while (scene_clock_monotonic_ns() - start < UINT64_C(15000000)) {
        scene_arch_cpu_relax();
    }
    const uint64_t pit = scene_timer_ticks();
    if (!preempt_without_pit() || scene_timer_ticks() != pit) {
        return false;
    }
    scene_log_line("Local timer preemption without IRQ0: verified");
    if (!wake_without_pit() || scene_timer_ticks() != pit || !scene_arch_irq_enable(0)) {
        return false;
    }
    scene_log_line("Local timer idle wait and callback without IRQ0: verified");
    /* Simulate a counter stopping without notifying the scheduler. IRQ0
     * must regain dispatch and allow an explicit fresh claim. */
    if (!watchdog_preempts() || scene_thread_uses_local_timer() ||
        !scene_local_timer_get_info(&info) || info.fallbacks != 1U || info.scheduler_owned ||
        !scene_thread_use_local_timer(true) || !scene_thread_use_local_timer(false) ||
        scene_thread_use_local_timer(false) || !scene_arch_interrupts_enabled()) {
        return false;
    }
    scene_log_line("Local timer stall and PIT recovery: verified");
    return true;
}
