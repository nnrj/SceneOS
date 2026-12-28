#include "thread_preempt.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/descriptors.h>
#include <scene/input.h>
#include <scene/irq.h>
#include <scene/local_timer.h>
#include <scene/log.h>
#include <scene/thread.h>
#include <scene/timer.h>
#include <scene/timer_queue.h>

#define PREEMPT_ROUNDS 12U

extern bool scene_test_preempt_registers(
    const volatile uint64_t *peer, uint64_t round, volatile uint64_t *own
);

/* The host also has a hard deadline in case the BSP never regains control. */
static bool run_workers(scene_thread_id first, scene_thread_id second) {
    const uint64_t start = scene_clock_monotonic_ns();
    for (;;) {
        struct scene_thread_info a;
        struct scene_thread_info b;
        if (!scene_thread_get_info(first, &a) ||
            (second != 0 && !scene_thread_get_info(second, &b))) {
            return false;
        }
        if (a.state == SCENE_THREAD_EXITED && (second == 0 || b.state == SCENE_THREAD_EXITED)) {
            return !scene_thread_preemption_stop() && scene_thread_reap(first) &&
                (second == 0 || scene_thread_reap(second)) && scene_thread_count() == 1U;
        }
        if (scene_clock_monotonic_ns() - start > UINT64_C(3000000000) ||
            scene_thread_idle_once() == SCENE_IDLE_INVALID) {
            return false;
        }
    }
}

struct spin_probe {
    volatile uint64_t progress;
    const volatile uint64_t *peer;
    bool complete;
};

static void spin_worker(void *context) {
    struct spin_probe *probe = context;
    const scene_thread_id id = scene_thread_current();
    struct scene_thread_info snapshot;
    if (!scene_thread_get_info(id, &snapshot) || scene_thread_preemption_stop() ||
        scene_thread_preemption_start(1U)) {
        return;
    }
    for (uint64_t round = 1; round <= PREEMPT_ROUNDS; ++round) {
        if (!scene_test_preempt_registers(probe->peer, round, &probe->progress) ||
            scene_arch_kernel_stack_top() != snapshot.stack_top ||
            !scene_arch_interrupts_enabled() || scene_thread_current() != id) {
            return;
        }
    }
    probe->complete = true;
}

static bool verify_spinning_workers(void) {
    struct spin_probe a = {0};
    struct spin_probe b = {.peer = &a.progress};
    a.peer = &b.progress;
    scene_thread_id first;
    scene_thread_id second;
    struct scene_preemption_info info;
    struct scene_local_timer_info local;
    const bool lapic = scene_thread_uses_local_timer();
    if (lapic && !scene_local_timer_get_info(&local)) {
        return false;
    }
    const uint64_t ticks = lapic ? local.scheduler_ticks : scene_timer_ticks();
    if (!scene_thread_create(spin_worker, &a, &first) ||
        !scene_thread_create(spin_worker, &b, &second) || scene_thread_preemption_stop() ||
        !run_workers(first, second) || !a.complete || !b.complete ||
        a.progress != PREEMPT_ROUNDS || b.progress != PREEMPT_ROUNDS ||
        !scene_thread_preemption_get_info(&info) || info.quantum_ticks != 2U ||
        info.timer_switches < PREEMPT_ROUNDS || info.deferred_switches != 0 ||
        (lapic && (!scene_local_timer_get_info(&local) || !local.scheduler_owned)) ||
        (lapic ? local.scheduler_ticks : scene_timer_ticks()) - ticks <
            info.timer_switches * info.quantum_ticks) {
        return false;
    }
    scene_log_u64("CPU-bound worker timer switches: ", info.timer_switches);
    return true;
}

struct busy_probe {
    volatile bool started;
    volatile bool stop;
};

static void spin_until_stopped(void *context) {
    struct busy_probe *probe = context;
    probe->started = true;
    while (!probe->stop) {
        /* Only IRQ return can give another thread a turn. */
    }
}

static void finish_immediately(void *context) {
    (void)context;
}

static bool verify_weighted_preemption(void) {
    /* Keep the initial slots occupied until both busy workers have been
     * allocated in a heap group. Run them across holes in the first group. */
    scene_thread_id retired[SCENE_THREAD_INITIAL_CAPACITY];
    for (size_t i = 0; i < SCENE_THREAD_INITIAL_CAPACITY; ++i) {
        if (!scene_thread_create(finish_immediately, 0, &retired[i])) {
            return false;
        }
    }
    const uint64_t start = scene_clock_monotonic_ns();
    for (size_t i = 0; i < SCENE_THREAD_INITIAL_CAPACITY; ++i) {
        struct scene_thread_info snapshot;
        for (;;) {
            if (!scene_thread_get_info(retired[i], &snapshot)) {
                return false;
            }
            if (snapshot.state == SCENE_THREAD_EXITED) {
                break;
            }
            if (scene_clock_monotonic_ns() - start > UINT64_C(1000000000) ||
                !scene_thread_yield()) {
                return false;
            }
        }
    }
    struct busy_probe high = {0};
    struct busy_probe low = {0};
    scene_thread_id first;
    scene_thread_id second;
    struct scene_preemption_info info;
    if (!scene_thread_create_with_priority(spin_until_stopped, &high,
            SCENE_THREAD_PRIORITY_HIGH, &first) ||
        !scene_thread_create_with_priority(spin_until_stopped, &low,
            SCENE_THREAD_PRIORITY_LOW, &second) ||
        scene_thread_worker_capacity() != 2U * SCENE_THREAD_INITIAL_CAPACITY ||
        !scene_thread_preemption_get_info(&info)) {
        return false;
    }
    for (size_t i = 0; i < SCENE_THREAD_INITIAL_CAPACITY; ++i) {
        if (!scene_thread_reap(retired[i])) {
            return false;
        }
    }
    /* The first pass may begin at a high-only phase after the prior exits.
     * Count a full two cycles to make the total independent of that phase. */
    const uint64_t before = info.timer_switches;
    const uintptr_t bootstrap_top = scene_arch_kernel_stack_top();
    uint64_t previous = before;
    unsigned low_pass = 0;
    for (unsigned pass = 1; pass <= 8U; ++pass) {
        if (scene_thread_idle_once() != SCENE_IDLE_ACTIVE ||
            scene_arch_kernel_stack_top() != bootstrap_top ||
            !scene_thread_preemption_get_info(&info)) {
            return false;
        }
        const uint64_t switches = info.timer_switches - previous;
        if (switches == 2U) {
            if (low_pass != 0 && pass - low_pass != 4U) {
                return false;
            }
            low_pass = pass;
        } else if (switches != 1U) {
            return false;
        }
        previous = info.timer_switches;
    }
    high.stop = low.stop = true;
    return info.timer_switches - before == 10U && high.started && low.started &&
        run_workers(first, second) &&
        scene_thread_worker_capacity() == SCENE_THREAD_INITIAL_CAPACITY;
}

struct deferred_probe {
    volatile bool inside;
    volatile bool observed;
    bool complete;
};

static void deferred_worker(void *context) {
    struct deferred_probe *probe = context;
    struct scene_preemption_info before;
    struct scene_preemption_info after;
    if (!scene_thread_preempt_disable() || !scene_thread_preempt_disable() ||
        !scene_thread_preemption_get_info(&before) || !scene_timer_wait_ticks(4U) ||
        !scene_thread_preempt_enable() || !scene_timer_wait_ticks(2U) ||
        !scene_thread_preemption_get_info(&after) || scene_thread_preempt_depth() != 1U ||
        after.timer_switches != before.timer_switches ||
        after.deferred_switches != before.deferred_switches) {
        scene_panic("Preemption inside a nested region");
    }
    probe->inside = true;
    if (!scene_thread_preempt_enable()) {
        scene_panic("Cannot leave outermost region");
    }
    probe->inside = false;
    probe->complete = probe->observed && scene_arch_interrupts_enabled() &&
        scene_thread_preempt_depth() == 0 && scene_thread_preemption_get_info(&after) &&
        after.deferred_switches == before.deferred_switches + 1U;
}

static bool verify_deferred(void) {
    struct deferred_probe probe = {0};
    scene_thread_id id;
    if (!scene_thread_create(deferred_worker, &probe, &id)) {
        return false;
    }
    /* Bootstrap must run during the outermost leave, before the worker
     * clears the marker. Earlier timer switches are allowed before entry. */
    const uint64_t start = scene_clock_monotonic_ns();
    while (!probe.inside) {
        struct scene_thread_info info;
        if (!scene_thread_get_info(id, &info) || info.state == SCENE_THREAD_EXITED ||
            scene_clock_monotonic_ns() - start > UINT64_C(1000000000) ||
            !scene_thread_yield()) {
            return false;
        }
    }
    probe.observed = true;
    return run_workers(id, 0) && probe.complete;
}

struct timeout_probe {
    volatile bool timed_out;
    volatile bool callback;
    volatile bool spinning;
    bool complete;
};

static void notify_bootstrap(void *context) {
    struct timeout_probe *probe = context;
    probe->callback = scene_thread_current() == 1U && scene_arch_interrupts_enabled();
}

static bool never_ready(void *context) {
    (void)context;
    return false;
}

static void waiting_worker(void *context) {
    struct timeout_probe *probe = context;
    struct scene_wait_queue queue = {0};
    const uint64_t deadline = scene_clock_monotonic_ns() + UINT64_C(120000000);
    probe->timed_out = scene_thread_wait_until(&queue, never_ready, 0, deadline) ==
        SCENE_WAIT_TIMED_OUT && scene_clock_monotonic_ns() >= deadline &&
        probe->spinning && scene_wait_queue_pending(&queue) == 0;
}

static void busy_worker(void *context) {
    struct timeout_probe *probe = context;
    scene_timer_id timer;
    if (!scene_timer_schedule_after(UINT64_C(20000000), notify_bootstrap, probe, &timer)) {
        return;
    }
    probe->spinning = true;
    const uint64_t start = scene_timer_ticks();
    while (!probe->timed_out || !probe->callback) {
        if (scene_timer_ticks() - start > 150U) {
            return;
        }
    }
    probe->complete = true;
}

static bool verify_timeout(void) {
    struct timeout_probe probe = {0};
    scene_thread_id first;
    scene_thread_id second;
    return scene_thread_create(waiting_worker, &probe, &first) &&
        scene_thread_create(busy_worker, &probe, &second) && run_workers(first, second) &&
        probe.complete && scene_timer_pending() == 0;
}

struct input_probe {
    volatile bool spinning;
    volatile bool received;
    bool finished;
    scene_input_subscription keys;
};

static void input_worker(void *context) {
    struct input_probe *probe = context;
    struct scene_input_event event;
    const uint64_t deadline = scene_clock_monotonic_ns() + UINT64_C(3000000000);
    for (unsigned index = 0; index < 2U; ++index) {
        if (scene_input_wait_until(&event, deadline) != SCENE_WAIT_SATISFIED ||
            event.type != SCENE_INPUT_EVENT_KEY || event.key.code != SCENE_KEY_A ||
            event.key.pressed != (index == 0) || !probe->spinning) {
            return;
        }
        struct scene_input_event copy;
        if (scene_input_read_until(probe->keys, &copy, 0) != SCENE_WAIT_SATISFIED ||
            copy.sequence != event.sequence || copy.key.pressed != event.key.pressed) {
            return;
        }
    }
    probe->received = true;
}

static void input_competitor(void *context) {
    struct input_probe *probe = context;
    probe->spinning = true;
    const uint64_t start = scene_timer_ticks();
    while (!probe->received) {
        if (scene_timer_ticks() - start > 350U) {
            return;
        }
    }
    probe->finished = true;
}

static bool verify_input(void) {
    struct input_probe probe = {.keys = scene_input_subscribe(SCENE_INPUT_KEYS, 2)};
    scene_thread_id first;
    scene_thread_id second;
    if (!probe.keys || scene_input_pending() != 0 ||
        !scene_thread_create(input_worker, &probe, &first) ||
        !scene_thread_create(input_competitor, &probe, &second)) {
        return false;
    }
    const uint64_t start = scene_clock_monotonic_ns();
    for (;;) {
        struct scene_thread_info receiver;
        struct scene_thread_info competitor;
        if (!scene_thread_yield() || !scene_thread_get_info(first, &receiver) ||
            !scene_thread_get_info(second, &competitor) ||
            scene_clock_monotonic_ns() - start > UINT64_C(1000000000)) {
            return false;
        }
        if (receiver.state == SCENE_THREAD_BLOCKED && probe.spinning &&
            competitor.state == SCENE_THREAD_READY) {
            break;
        }
    }
    scene_log_line("Waiting for A during preemptive scheduling");
    return run_workers(first, second) && probe.finished && scene_input_unsubscribe(probe.keys) &&
        scene_input_pending() == 0 && scene_input_dropped() == 0;
}

struct irq_owner {
    volatile uint32_t calls;
    volatile bool owned;
    bool passed;
};

static void count_dispatch(uint32_t irq, void *context) {
    struct irq_owner *owner = context;
    if (irq == 15U && !scene_arch_interrupts_enabled()) {
        ++owner->calls;
    }
}

static void own_irq(void *context) {
    struct irq_owner *owner = context;
    if (!scene_irq_attach(15, count_dispatch, owner)) {
        return;
    }
    owner->owned = true;
    const uint64_t start = scene_timer_ticks();
    while (owner->calls == 0 && scene_timer_ticks() - start < 50U) {
        /* A competing worker can take the CPU only through a PIT switch. */
    }
    owner->passed = owner->calls == 1U && scene_irq_detach(15, count_dispatch, owner) &&
        !scene_irq_dispatch(15) && scene_arch_interrupts_enabled();
}

static void compete_irq(void *context) {
    struct irq_owner *owner = context;
    while (!owner->owned) {
        if (!scene_thread_yield()) {
            return;
        }
    }
    struct irq_owner other = {0};
    const uint64_t state = scene_arch_interrupts_save();
    const bool held = !scene_irq_attach(15, count_dispatch, &other) &&
        !scene_irq_detach(15, count_dispatch, &other) && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    if (held && scene_arch_interrupts_enabled()) {
        (void)scene_irq_dispatch(15);
    }
}

static bool verify_irq_owner(void) {
    const size_t count = scene_irq_registered_count();
    struct irq_owner owner = {0};
    scene_thread_id first;
    scene_thread_id second;
    return scene_thread_create(own_irq, &owner, &first) &&
        scene_thread_create(compete_irq, &owner, &second) && run_workers(first, second) &&
        owner.passed && scene_irq_registered_count() == count;
}

bool scene_thread_preempt_self_test(void) {
    struct scene_preemption_info info;
    const uint64_t state = scene_arch_interrupts_save();
    const bool rejected = !scene_thread_preemption_start(1U) &&
        !scene_thread_preemption_stop() && scene_thread_preemption_get_info(&info) &&
        info.quantum_ticks == 0 && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    if (!rejected || scene_thread_preemption_get_info(0) || scene_thread_preemption_stop() ||
        scene_thread_preemption_start(0) || !scene_thread_preempt_disable() ||
        scene_thread_preemption_start(2U) || !scene_thread_preempt_enable() ||
        !scene_thread_preemption_start(2U) || scene_thread_preemption_start(1U) ||
        !verify_spinning_workers()) {
        return false;
    }
    scene_log_line("Non-yielding workers and interrupt register restore: verified");
    if (!verify_weighted_preemption()) {
        return false;
    }
    scene_log_line("Weighted timer dispatch with busy workers: verified");
    scene_log_line("Timer worker and bootstrap entry stack selection: verified");
    if (!verify_deferred()) {
        return false;
    }
    scene_log_line("Deferred preemption at outermost leave: verified");
    if (!verify_timeout()) {
        return false;
    }
    scene_log_line("Wait timeout during CPU-bound work: verified");
    if (!verify_input()) {
        return false;
    }
    scene_log_line("Input IRQ wake with a CPU-bound peer: verified");
    if (!scene_thread_preemption_stop() || scene_thread_preemption_stop() ||
        !scene_thread_preemption_get_info(&info) || info.quantum_ticks != 0 ||
        info.deferred_switches != 1U || !scene_thread_preemption_start(1U) ||
        !scene_thread_preemption_get_info(&info) || info.quantum_ticks != 1U ||
        info.timer_switches != 0 || info.deferred_switches != 0) {
        return false;
    }
    if (!verify_irq_owner()) {
        return false;
    }
    scene_log_line("Preempted IRQ owner and exclusive dispatch: verified");
    if (!scene_preempt_memory_self_test() || !scene_thread_preemption_stop()) {
        return false;
    }
    scene_log_line("Timer preemption stop and restart: verified");
    return scene_arch_interrupts_enabled() && scene_thread_count() == 1U;
}
