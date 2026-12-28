#include "thread.h"

#include <scene/arch.h>
#include <scene/log.h>
#include <scene/thread.h>
#include <scene/timer_queue.h>

struct counter {
    unsigned visits;
    bool stop;
};

static void count_visit(void *context) {
    struct counter *counter = context;
    while (!counter->stop) {
        ++counter->visits;
        if (!scene_thread_yield()) {
            scene_panic("Priority worker cannot yield");
        }
    }
}

static void on_pass(void *context) {
    unsigned *calls = context;
    if (scene_thread_current() != 1U || !scene_arch_interrupts_enabled()) {
        scene_panic("Timer outside bootstrap");
    }
    ++*calls;
}

static bool check_passes(struct counter *low, struct counter *normal, struct counter *high) {
    low->visits = normal->visits = high->visits = 0;
    unsigned calls = 0;
    for (unsigned pass = 1; pass <= 8U; ++pass) {
        scene_timer_id timer;
        if (!scene_timer_schedule_at(0, on_pass, &calls, &timer) ||
            scene_thread_idle_once() != SCENE_IDLE_ACTIVE || calls != pass ||
            low->visits != (pass + 3U) / 4U || normal->visits != (pass + 1U) / 2U ||
            high->visits != pass) {
            return false;
        }
    }
    return scene_timer_pending() == 0;
}

struct waiter {
    struct scene_wait_queue queue;
    bool ready;
    bool finished;
};

static bool ready(void *context) {
    return ((struct waiter *)context)->ready;
}

static void wait_worker(void *context) {
    struct waiter *waiter = context;
    struct scene_thread_info info;
    const scene_thread_id id = scene_thread_current();
    waiter->finished = scene_thread_set_priority(id, SCENE_THREAD_PRIORITY_LOW) &&
        scene_thread_wait(&waiter->queue, ready, waiter) &&
        scene_thread_get_info(id, &info) && info.priority == SCENE_THREAD_PRIORITY_HIGH;
}

static bool check_blocked(void) {
    struct waiter waiter = {0};
    struct counter low = {0};
    scene_thread_id first;
    scene_thread_id second;
    struct scene_thread_info info;
    if (!scene_thread_create(wait_worker, &waiter, &first) ||
        !scene_thread_create_with_priority(count_visit, &low, SCENE_THREAD_PRIORITY_LOW, &second) ||
        !scene_thread_yield() || low.visits != 1U || !scene_thread_get_info(first, &info) ||
        info.state != SCENE_THREAD_BLOCKED || info.priority != SCENE_THREAD_PRIORITY_LOW ||
        !scene_thread_set_priority(first, SCENE_THREAD_PRIORITY_HIGH) ||
        scene_wait_queue_pending(&waiter.queue) != 1U) {
        return false;
    }
    waiter.ready = true;
    if (!scene_wait_queue_wake_one(&waiter.queue) || waiter.finished ||
        scene_thread_idle_once() != SCENE_IDLE_ACTIVE || !waiter.finished ||
        low.visits != 1U || !scene_thread_reap(first)) {
        return false;
    }
    /* Only a LOW worker remains. Do not HLT or waste an idle pass. */
    low.stop = true;
    return scene_thread_idle_once() == SCENE_IDLE_ACTIVE && scene_thread_reap(second);
}

bool scene_thread_priority_self_test(void) {
    struct counter a = {0};
    struct counter b = {0};
    struct counter c = {0};
    scene_thread_id first;
    scene_thread_id second;
    scene_thread_id third;
    scene_thread_id sentinel = UINT64_MAX;
    struct scene_thread_info info;
    if (scene_thread_create_with_priority(count_visit, &a, 0, &sentinel) ||
        sentinel != UINT64_MAX || scene_thread_set_priority(0, SCENE_THREAD_PRIORITY_HIGH) ||
        scene_thread_set_priority(scene_thread_current(), SCENE_THREAD_PRIORITY_LOW) ||
        !scene_thread_create_with_priority(count_visit, &a, SCENE_THREAD_PRIORITY_LOW, &first) ||
        !scene_thread_create(count_visit, &b, &second) ||
        !scene_thread_create_with_priority(count_visit, &c, SCENE_THREAD_PRIORITY_HIGH, &third) ||
        scene_thread_set_priority(second, SCENE_THREAD_PRIORITY_HIGH + 1)) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const bool rejected = !scene_thread_set_priority(first, SCENE_THREAD_PRIORITY_HIGH) &&
        scene_thread_get_info(first, &info) && info.priority == SCENE_THREAD_PRIORITY_LOW &&
        !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(state);
    if (!rejected || !check_passes(&a, &b, &c) ||
        !scene_thread_set_priority(first, SCENE_THREAD_PRIORITY_HIGH) ||
        !scene_thread_set_priority(third, SCENE_THREAD_PRIORITY_LOW) ||
        !check_passes(&c, &b, &a)) {
        return false;
    }
    a.stop = b.stop = c.stop = true;
    if (!scene_thread_yield() || scene_thread_set_priority(first, SCENE_THREAD_PRIORITY_LOW) ||
        !scene_thread_reap(first) || !scene_thread_reap(second) || !scene_thread_reap(third) ||
        scene_thread_set_priority(first, SCENE_THREAD_PRIORITY_HIGH)) {
        return false;
    }
    scene_log_line("Weighted dispatch and bootstrap timer progress: verified");
    if (!check_blocked() || scene_thread_count() != 1U || !scene_arch_interrupts_enabled()) {
        return false;
    }
    scene_log_line("Worker priority updates and low-only idle: verified");
    return true;
}
