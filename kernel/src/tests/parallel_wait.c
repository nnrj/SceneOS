#include "smp.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/log.h>
#include <scene/thread.h>

#define LIMIT UINT64_C(3000000000)
#define AP_ONE UINT32_C(2)
#define AP_TWO UINT32_C(4)

struct wait_case {
    struct scene_wait_queue *queue;
    scene_thread_id id;
    uint64_t deadline;
    enum scene_wait_result result;
    uint32_t checks;
    bool ready;
};

static bool until_state(scene_thread_id id, enum scene_thread_state expected) {
    const uint64_t end = scene_clock_monotonic_ns() + LIMIT;
    struct scene_thread_info info;
    while (scene_thread_get_info(id, &info)) {
        if (info.state == expected) {
            return true;
        }
        if (scene_clock_monotonic_ns() >= end || !scene_thread_yield()) {
            break;
        }
    }
    return false;
}

static bool test_condition(void *context) {
    struct wait_case *c = context;
    if (scene_arch_interrupts_enabled()) {
        scene_panic("IF enabled in SMP wait condition");
    }
    ++c->checks;
    return __atomic_load_n(&c->ready, __ATOMIC_ACQUIRE);
}

static void wait_entry(void *context) {
    struct wait_case *c = context;
    c->result = scene_thread_wait_until(c->queue, test_condition, c, c->deadline);
    if (!scene_arch_interrupts_enabled()) {
        scene_panic("IF lost on SMP wake");
    }
}

static bool begin_wait(struct wait_case *c, struct scene_wait_queue *q, uint32_t mask) {
    *c = (struct wait_case){.queue = q, .deadline = SCENE_WAIT_FOREVER};
    const bool started = mask ?
        scene_thread_create_parallel(wait_entry, c, SCENE_THREAD_PRIORITY_NORMAL, mask, &c->id) :
        scene_thread_create(wait_entry, c, &c->id);
    return started && until_state(c->id, SCENE_THREAD_BLOCKED);
}

static bool finish_wait(struct wait_case *c, enum scene_wait_result expected, unsigned checks) {
    return until_state(c->id, SCENE_THREAD_EXITED) && c->result == expected &&
        c->checks == checks && scene_thread_reap(c->id);
}

struct notify_case {
    struct wait_case *c;
    bool success;
    bool cancel;
};

static void notify_peer(void *context) {
    struct notify_case *n = context;
    const uint64_t state = scene_arch_interrupts_save();
    n->success = n->cancel ? scene_thread_cancel_wait(n->c->id) :
        scene_wait_queue_wake_one(n->c->queue);
    n->success = n->success && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
}

static bool remote_notify(struct wait_case *c, bool cancel) {
    struct notify_case n = {.c = c, .cancel = cancel};
    scene_thread_id id;
    const uint32_t mask = scene_cpu_count() > 2 ? AP_TWO : AP_ONE;
    return scene_thread_create_parallel(notify_peer, &n, SCENE_THREAD_PRIORITY_HIGH, mask, &id) &&
        until_state(id, SCENE_THREAD_EXITED) && n.success && scene_thread_reap(id);
}

static bool mixed_fifo(void) {
    struct scene_wait_queue queue = {0};
    struct wait_case c[4];
    if (!begin_wait(&c[0], &queue, 0) || !begin_wait(&c[1], &queue, AP_ONE) ||
        !begin_wait(&c[2], &queue, 0) || !begin_wait(&c[3], &queue, AP_ONE) ||
        scene_wait_queue_pending(&queue) != 4) {
        return false;
    }
    for (size_t i = 0; i < 4; ++i) {
        __atomic_store_n(&c[i].ready, true, __ATOMIC_RELEASE);
    }
    return remote_notify(&c[0], false) && finish_wait(&c[0], SCENE_WAIT_SATISFIED, 2) &&
        scene_wait_queue_pending(&queue) == 3 && remote_notify(&c[1], false) &&
        finish_wait(&c[1], SCENE_WAIT_SATISFIED, 2) &&
        scene_wait_queue_wake_all(&queue) == 2 &&
        finish_wait(&c[2], SCENE_WAIT_SATISFIED, 2) &&
        finish_wait(&c[3], SCENE_WAIT_SATISFIED, 2) && !scene_wait_queue_pending(&queue);
}

static bool cancellation(void) {
    struct scene_wait_queue queue = {0};
    struct wait_case a, b, c;
    return begin_wait(&a, &queue, AP_ONE) && begin_wait(&b, &queue, 0) &&
        begin_wait(&c, &queue, AP_ONE) && remote_notify(&b, true) &&
        finish_wait(&b, SCENE_WAIT_CANCELLED, 1) && !scene_thread_cancel_wait(b.id) &&
        remote_notify(&a, true) && finish_wait(&a, SCENE_WAIT_CANCELLED, 1) &&
        scene_thread_cancel_wait(c.id) && finish_wait(&c, SCENE_WAIT_CANCELLED, 1) &&
        scene_wait_queue_pending(&queue) == 0;
}

static void nap(void *context) {
    struct wait_case *c = context;
    c->result = scene_thread_sleep_until(c->deadline);
    if (c->result == SCENE_WAIT_SATISFIED && scene_clock_monotonic_ns() < c->deadline) {
        scene_panic("AP woke before deadline");
    }
    __atomic_store_n(&c->ready, true, __ATOMIC_RELEASE);
}

static bool deadlines(void) {
    struct scene_wait_queue q = {0};
    struct wait_case a = {.queue = &q, .deadline = scene_clock_monotonic_ns() + UINT64_C(120000000)};
    if (!scene_thread_create_parallel(wait_entry, &a, SCENE_THREAD_PRIORITY_NORMAL, AP_ONE, &a.id) ||
        !until_state(a.id, SCENE_THREAD_BLOCKED) || !scene_wait_queue_wake_one(&q) ||
        !until_state(a.id, SCENE_THREAD_BLOCKED) || !finish_wait(&a, SCENE_WAIT_TIMED_OUT, 2) ||
        scene_wait_queue_pending(&q)) {
        return false;
    }
    a = (struct wait_case){.deadline = scene_clock_monotonic_ns() + UINT64_C(35000000)};
    if (!scene_thread_create_parallel(nap, &a, SCENE_THREAD_PRIORITY_NORMAL, AP_ONE, &a.id)) {
        return false;
    }
    /* Keep bootstrap off the scheduler. PIT must expire the AP sleep. */
    while (!__atomic_load_n(&a.ready, __ATOMIC_ACQUIRE)) {
        if (scene_clock_monotonic_ns() > a.deadline + LIMIT) {
            return false;
        }
        scene_arch_cpu_relax();
    }
    if (!finish_wait(&a, SCENE_WAIT_SATISFIED, 0)) {
        return false;
    }
    a = (struct wait_case){.deadline = SCENE_WAIT_FOREVER - 1U};
    return scene_thread_create_parallel(nap, &a, SCENE_THREAD_PRIORITY_NORMAL, AP_ONE, &a.id) &&
        until_state(a.id, SCENE_THREAD_BLOCKED) && scene_thread_cancel_wait(a.id) &&
        finish_wait(&a, SCENE_WAIT_CANCELLED, 0);
}

/* The real worker pauses after releasing the FIFO lock, still on its
 * original stack with IF clear. Only the focused SMP build includes this. */
static struct scene_wait_queue gap_queue;
static bool in_gap;
static bool resume_gap;

void scene_test_wait_gap(const struct scene_wait_queue *queue) {
    if (queue != &gap_queue) {
        return;
    }
    __atomic_store_n(&in_gap, true, __ATOMIC_RELEASE);
    const uint64_t end = scene_clock_monotonic_ns() + LIMIT;
    while (!__atomic_load_n(&resume_gap, __ATOMIC_ACQUIRE)) {
        if (scene_clock_monotonic_ns() > end) {
            scene_panic("Wake race test stalled");
        }
        scene_arch_poll_invalidation();
        scene_arch_cpu_relax();
    }
}

static bool race(bool cancel) {
    __atomic_store_n(&in_gap, false, __ATOMIC_RELEASE);
    __atomic_store_n(&resume_gap, false, __ATOMIC_RELEASE);
    struct wait_case c = {.queue = &gap_queue, .deadline = SCENE_WAIT_FOREVER};
    if (!scene_thread_create_parallel(wait_entry, &c, SCENE_THREAD_PRIORITY_NORMAL,
            scene_thread_parallel_cpus(), &c.id)) {
        return false;
    }
    const uint64_t end = scene_clock_monotonic_ns() + LIMIT;
    while (!__atomic_load_n(&in_gap, __ATOMIC_ACQUIRE)) {
        if (scene_clock_monotonic_ns() > end) {
            return false;
        }
        scene_arch_cpu_relax();
    }
    __atomic_store_n(&c.ready, true, __ATOMIC_RELEASE);
    const bool woke = cancel ? scene_thread_cancel_wait(c.id) :
        scene_wait_queue_wake_one(&gap_queue);
    struct scene_thread_info info;
    const bool held = woke && !scene_wait_queue_pending(&gap_queue) &&
        scene_thread_get_info(c.id, &info) && info.state == SCENE_THREAD_RUNNING &&
        !scene_thread_cancel_wait(c.id) && !scene_thread_reap(c.id);
    __atomic_store_n(&resume_gap, true, __ATOMIC_RELEASE);
    return held && finish_wait(&c, cancel ? SCENE_WAIT_CANCELLED : SCENE_WAIT_SATISFIED,
        cancel ? 1U : 2U);
}

/* Reverse the roles. A remote notification can target the BSP even before
 * it has committed BLOCKED. The IPI must stay pending until the switch. */
static void wake_boot_worker(void *context) {
    struct wait_case *c = context;
    const uint64_t end = scene_clock_monotonic_ns() + LIMIT;
    while (!__atomic_load_n(&in_gap, __ATOMIC_ACQUIRE)) {
        if (scene_clock_monotonic_ns() > end) {
            scene_panic("BSP wait hook missed");
        }
        scene_arch_cpu_relax();
    }
    __atomic_store_n(&c->ready, true, __ATOMIC_RELEASE);
    if (!scene_wait_queue_wake_one(c->queue) || scene_wait_queue_pending(c->queue) ||
        scene_thread_cancel_wait(c->id)) {
        scene_panic("BSP wait notification failed");
    }
    __atomic_store_n(&resume_gap, true, __ATOMIC_RELEASE);
}

static bool reverse_race(void) {
    __atomic_store_n(&in_gap, false, __ATOMIC_RELEASE);
    __atomic_store_n(&resume_gap, false, __ATOMIC_RELEASE);
    struct wait_case c = {.queue = &gap_queue, .deadline = SCENE_WAIT_FOREVER};
    scene_thread_id sender;
    return scene_thread_create(wait_entry, &c, &c.id) &&
        scene_thread_create_parallel(wake_boot_worker, &c, SCENE_THREAD_PRIORITY_NORMAL,
            AP_ONE, &sender) && finish_wait(&c, SCENE_WAIT_SATISFIED, 2) &&
        until_state(sender, SCENE_THREAD_EXITED) && scene_thread_reap(sender);
}

bool scene_test_parallel_wait(void) {
    if (!mixed_fifo() || !cancellation()) {
        scene_panic("Mixed wait FIFO or cancellation failed");
    }
    scene_log_line("Mixed BSP/AP FIFO, remote wake and cancellation: verified");
    if (!deadlines()) {
        scene_panic("AP deadline or sleep failed");
    }
    scene_log_line("AP timed wait, spurious wake and interruptible sleep: verified");
    if (!race(false) || !race(true)) {
        scene_panic("Wake before AP stack switch failed");
    }
    scene_log_line("Wake and cancellation before AP stack switch: verified");
    if (!reverse_race()) {
        scene_panic("Wake before BSP stack switch failed");
    }
    scene_log_line("Remote wake before BSP stack switch: verified");
    return true;
}
