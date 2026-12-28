#include "thread_wait.h"

#include "../core/thread_internal.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/physical.h>
#include <scene/thread.h>

struct join_probe {
    scene_thread_id target;
    uint64_t deadline;
    enum scene_wait_result result;
    bool complete;
};

static void join_worker(void *context) {
    struct join_probe *p = context;
    const uint64_t flags = scene_arch_interrupts_save();
    const bool rejected = scene_thread_join_until(p->target, 0) == SCENE_WAIT_INVALID &&
        scene_thread_sleep_until(0) == SCENE_WAIT_INVALID && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(flags);
    if (!rejected || !scene_thread_preempt_disable() ||
        scene_thread_join_until(p->target, 0) != SCENE_WAIT_INVALID ||
        scene_thread_sleep_until(0) != SCENE_WAIT_INVALID || !scene_thread_preempt_enable() ||
        scene_thread_join_until(scene_thread_current(), 0) != SCENE_WAIT_INVALID ||
        scene_thread_join_until(1, 0) != SCENE_WAIT_INVALID ||
        scene_thread_join_until(UINT64_MAX, 0) != SCENE_WAIT_INVALID) {
        return;
    }
    p->result = scene_thread_join_until(p->target, p->deadline);
    p->complete = scene_arch_interrupts_enabled();
}

static void empty(void *context) {
    (void)context;
}

static void nap(void *context) {
    struct join_probe *p = context;
    if (scene_thread_sleep_until(SCENE_WAIT_FOREVER) != SCENE_WAIT_INVALID ||
        scene_thread_sleep_until(0) != SCENE_WAIT_SATISFIED) {
        return;
    }
    p->result = scene_thread_sleep_until(p->deadline);
    p->complete = scene_arch_interrupts_enabled() &&
        (p->result == SCENE_WAIT_CANCELLED || scene_clock_monotonic_ns() >= p->deadline);
}

static bool has_state(scene_thread_id id, enum scene_thread_state state) {
    struct scene_thread_info info;
    return scene_thread_get_info(id, &info) && info.state == state;
}

static bool drive_until_exit(scene_thread_id id) {
    const uint64_t start = scene_clock_monotonic_ns();
    while (!has_state(id, SCENE_THREAD_EXITED)) {
        if (scene_clock_monotonic_ns() - start > UINT64_C(1000000000) ||
            scene_thread_idle_once() == SCENE_IDLE_INVALID) {
            return false;
        }
    }
    return true;
}

static bool verify_ownership(void) {
    /* Place the joiner first. Even after exit notifies it, the rival and
     * bootstrap run before the owner can actually release the stack. */
    struct join_probe owner = {.deadline = SCENE_WAIT_FOREVER};
    struct join_probe rival = {0};
    scene_thread_id first, third;
    if (scene_thread_sleep_until(0) != SCENE_WAIT_INVALID ||
        !scene_thread_create(join_worker, &owner, &first) ||
        !scene_thread_create(empty, 0, &owner.target)) {
        return false;
    }
    rival.target = owner.target;
    struct scene_thread_info ignored;
    if (!scene_thread_create(join_worker, &rival, &third) ||
        scene_thread_join_until(owner.target, 0) != SCENE_WAIT_INVALID ||
        !scene_thread_yield() || !rival.complete || rival.result != SCENE_WAIT_INVALID ||
        !has_state(first, SCENE_THREAD_READY) || !has_state(owner.target, SCENE_THREAD_EXITED) ||
        scene_thread_reap(owner.target) || scene_thread_cancel_wait(first) ||
        !scene_thread_yield() || !owner.complete || owner.result != SCENE_WAIT_SATISFIED ||
        scene_thread_get_info(owner.target, &ignored) ||
        !scene_thread_reap(first) || !scene_thread_reap(third)) {
        return false;
    }
    /* A completed target is collectible with a deadline of zero. */
    if (!scene_thread_create(empty, 0, &owner.target) || !scene_thread_yield() ||
        scene_thread_reap_process(owner.target)) {
        return false;
    }
    owner.deadline = 0;
    owner.complete = false;
    return scene_thread_create(join_worker, &owner, &first) && scene_thread_yield() &&
        owner.complete && owner.result == SCENE_WAIT_SATISFIED && scene_thread_reap(first) &&
        !scene_thread_reap(owner.target);
}

static bool verify_process_owner(void) {
    /* Exercise the same private-root worker contract as process creation.
     * Completion must remain available to parent wait, even after exit. */
    scene_space_id space;
    struct join_probe p = {.deadline = SCENE_WAIT_FOREVER};
    scene_thread_id id;
    return scene_space_create(&space) &&
        scene_thread_create_process(space, empty, 0, &p.target) &&
        scene_thread_create(join_worker, &p, &id) && scene_thread_yield() &&
        p.complete && p.result == SCENE_WAIT_INVALID && has_state(p.target, SCENE_THREAD_EXITED) &&
        !scene_thread_reap(p.target) && !scene_space_destroy(space) &&
        scene_thread_reap_process(p.target) && scene_space_destroy(space) && scene_thread_reap(id);
}

static bool verify_sleep(void) {
    struct join_probe timer = {.deadline = scene_clock_monotonic_ns() + UINT64_C(50000000)};
    struct join_probe watcher = {.deadline = SCENE_WAIT_FOREVER};
    scene_thread_id id;
    return scene_thread_create(nap, &timer, &watcher.target) &&
        scene_thread_create(join_worker, &watcher, &id) && scene_thread_yield() &&
        has_state(id, SCENE_THREAD_BLOCKED) && has_state(watcher.target, SCENE_THREAD_BLOCKED) &&
        drive_until_exit(id) && watcher.complete && watcher.result == SCENE_WAIT_SATISFIED &&
        timer.complete && timer.result == SCENE_WAIT_SATISFIED &&
        scene_thread_reap(id) && scene_thread_count() == 1U;
}

static bool verify_cancel(void) {
    struct join_probe timer = {.deadline = SCENE_WAIT_FOREVER - 1U};
    struct join_probe watcher = {.deadline = SCENE_WAIT_FOREVER};
    scene_thread_id id;
    if (!scene_thread_create(nap, &timer, &watcher.target) ||
        !scene_thread_create(join_worker, &watcher, &id) || !scene_thread_yield() ||
        !scene_thread_cancel_wait(id) || !scene_thread_cancel_wait(watcher.target) ||
        !scene_thread_yield() || !timer.complete || timer.result != SCENE_WAIT_CANCELLED ||
        !watcher.complete || watcher.result != SCENE_WAIT_CANCELLED ||
        !scene_thread_reap(watcher.target) || !scene_thread_reap(id)) {
        return false;
    }
    watcher.complete = false;
    watcher.deadline = scene_clock_monotonic_ns() + UINT64_C(30000000);
    timer.complete = false;
    return scene_thread_create(nap, &timer, &watcher.target) &&
        scene_thread_create(join_worker, &watcher, &id) && drive_until_exit(id) &&
        watcher.complete && watcher.result == SCENE_WAIT_TIMED_OUT && !timer.complete &&
        scene_thread_cancel_wait(watcher.target) && scene_thread_yield() &&
        scene_thread_reap(watcher.target) && scene_thread_reap(id);
}

static bool verify_cancel_before_reuse(void) {
    struct join_probe owner = {.deadline = SCENE_WAIT_FOREVER};
    struct join_probe timer = {.deadline = SCENE_WAIT_FOREVER - 1U};
    scene_thread_id id;
    if (!scene_thread_create(nap, &timer, &owner.target) ||
        !scene_thread_create(join_worker, &owner, &id) || !scene_thread_yield() ||
        !scene_thread_cancel_wait(id) || !scene_thread_cancel_wait(owner.target)) {
        return false;
    }
    /* Reclaim the cancelled target before the former joiner runs by giving
     * it a full round to itself. */
    if (!scene_thread_set_priority(id, SCENE_THREAD_PRIORITY_LOW) ||
        !scene_thread_set_priority(owner.target, SCENE_THREAD_PRIORITY_HIGH) ||
        !scene_thread_yield() || !has_state(id, SCENE_THREAD_READY) ||
        !scene_thread_reap(owner.target)) {
        return false;
    }
    scene_thread_id replacement;
    return scene_thread_create(empty, 0, &replacement) && replacement != owner.target &&
        drive_until_exit(id) && owner.complete && owner.result == SCENE_WAIT_CANCELLED &&
        scene_thread_reap(id) && scene_thread_reap(replacement);
}

static bool verify_cycle(void) {
    struct join_probe a = {.deadline = SCENE_WAIT_FOREVER};
    struct join_probe b = {.deadline = SCENE_WAIT_FOREVER};
    struct join_probe c = {.deadline = SCENE_WAIT_FOREVER};
    return scene_thread_create(join_worker, &a, &c.target) &&
        scene_thread_create(join_worker, &b, &a.target) &&
        scene_thread_create(join_worker, &c, &b.target) &&
        drive_until_exit(c.target) && c.complete && c.result == SCENE_WAIT_INVALID &&
        a.complete && a.result == SCENE_WAIT_SATISFIED &&
        b.complete && b.result == SCENE_WAIT_SATISFIED && scene_thread_reap(c.target) &&
        scene_thread_count() == 1U;
}

static void join_tail(void *context) {
    struct join_probe *p = context;
    p->complete = scene_thread_join(p->target) && !scene_thread_join(p->target);
}

static bool verify_group(void) {
    struct join_probe p = {0};
    scene_thread_id ids[SCENE_THREAD_INITIAL_CAPACITY];
    if (!scene_thread_create(join_tail, &p, &ids[0])) {
        return false;
    }
    for (size_t i = 1; i < SCENE_THREAD_INITIAL_CAPACITY; ++i) {
        if (!scene_thread_create(empty, 0, &ids[i])) {
            return false;
        }
    }
    if (!scene_thread_create(empty, 0, &p.target) ||
        scene_thread_worker_capacity() != 2U * SCENE_THREAD_INITIAL_CAPACITY ||
        !drive_until_exit(ids[0]) || !p.complete ||
        scene_thread_worker_capacity() != SCENE_THREAD_INITIAL_CAPACITY) {
        return false;
    }
    for (size_t i = 0; i < SCENE_THREAD_INITIAL_CAPACITY; ++i) {
        if (!scene_thread_reap(ids[i])) {
            return false;
        }
    }
    return true;
}

bool scene_thread_join_self_test(void) {
    const size_t heap = scene_heap_allocated_bytes();
    const uint64_t frames = scene_physical_free_pages();
    if (!verify_ownership() || !verify_process_owner() || !verify_sleep()) {
        return false;
    }
    scene_log_line("Worker sleep, join and exit ownership: verified");
    if (!verify_cancel() || !verify_cancel_before_reuse() || !verify_cycle() || !verify_group() ||
        scene_thread_count() != 1U || scene_heap_allocated_bytes() != heap ||
        scene_physical_free_pages() != frames) {
        return false;
    }
    scene_log_line("Join cancellation, deadline, cycle and reuse: verified");
    return true;
}
