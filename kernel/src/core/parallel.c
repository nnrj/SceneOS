#include "thread_private.h"
#include "thread_internal.h"
#include "../memory/space_internal.h"
#include "local_timer_math.h"

#include <scene/boot.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/interrupts.h>
#include <scene/log.h>
#include <scene/timer.h>

#define SLOTS SCENE_THREAD_CAPACITY
#define BIT(cpu) (UINT32_C(1) << (cpu))
#define SAMPLE_NS UINT64_C(15000000)
#define WATCHDOG_NS UINT64_C(40000000)

_Static_assert(SLOTS <= 32 && SCENE_BOOT_MAX_CPUS <= 32, "CPU and completion mask widths");

/* The run queue contains only explicitly parallel workers. A worker remains
 * RUNNING until its old processor has saved the complete continuation and
 * switched to the dispatcher stack. No lock spans a switch or an IPI. */
struct parallel_worker {
    struct thread *thread;
    struct scene_parallel_info info;
    enum scene_thread_state state;
    uint32_t quantum;
    bool wake_pending;
};

struct dispatcher {
    struct scene_arch_context continuation;
    struct parallel_worker *active;
    uint64_t last_tick;
    uint32_t reload;
    size_t cursor;
    bool armed;
    bool running;
    bool exiting;
    bool blocking;
    bool deferred;
    bool forced;
    bool watchdog;
};

static struct dispatcher dispatchers[SCENE_BOOT_MAX_CPUS];
static struct parallel_worker workers[SLOTS];
static uint32_t available;
static uint32_t completed;
static uint32_t lock_next;
static uint32_t lock_owner;

/* IF clear. Never wait on the memory allocator or run callbacks here. */
static void lock_queue(void) {
    const uint32_t ticket = __atomic_fetch_add(&lock_next, 1U, __ATOMIC_RELAXED);
    while (__atomic_load_n(&lock_owner, __ATOMIC_ACQUIRE) != ticket) {
        scene_arch_poll_invalidation();
        scene_arch_cpu_relax();
    }
}

static void unlock_queue(void) {
    (void)__atomic_fetch_add(&lock_owner, 1U, __ATOMIC_RELEASE);
}

static void wake_idle(uint32_t mask, size_t self) {
    for (size_t i = 1; i < scene_cpu_count(); ++i) {
        if (i != self && (mask & BIT(i)) &&
            !__atomic_load_n(&dispatchers[i].running, __ATOMIC_ACQUIRE)) {
            scene_arch_kick_cpu(i);
        }
    }
}

static void calibrate(size_t cpu, void *context) {
    (void)context;
    if (!cpu) {
        return;
    }
    uint64_t flags = scene_arch_interrupts_save();
    const bool started = scene_arch_local_timer_configure(UINT32_MAX, false, true);
    const uint64_t start = scene_clock_monotonic_ns();
    const uint32_t first = scene_arch_local_timer_current_count();
    scene_arch_interrupts_restore(flags);
    if (!started) {
        return;
    }
    while (scene_clock_monotonic_ns() - start < SAMPLE_NS) {
        scene_arch_cpu_relax();
    }
    flags = scene_arch_interrupts_save();
    const uint32_t last = scene_arch_local_timer_current_count();
    const uint64_t elapsed = scene_clock_monotonic_ns() - start;
    scene_arch_local_timer_stop();
    scene_arch_interrupts_restore(flags);
    uint64_t hz;
    if (scene_local_timer_measure_frequency(first, last, elapsed,
            SCENE_LOCAL_TIMER_NS_PER_SECOND, &hz)) {
        (void)scene_local_timer_periodic_count(hz, scene_timer_frequency(), &dispatchers[cpu].reload);
    }
}

void scene_parallel_init(void) {
    if (scene_cpu_count() > 1U && scene_cpu_run_all(calibrate, 0)) {
        uint32_t mask = 0;
        for (size_t i = 1; i < scene_cpu_count(); ++i) {
            if (dispatchers[i].reload) {
                mask |= BIT(i);
            }
        }
        __atomic_store_n(&available, mask, __ATOMIC_RELEASE);
    }
}

uint32_t scene_thread_parallel_cpus(void) {
    return __atomic_load_n(&available, __ATOMIC_ACQUIRE);
}

struct thread *scene_parallel_current(size_t cpu) {
    const struct parallel_worker *w = dispatchers[cpu].active;
    return w ? w->thread : 0;
}

void scene_parallel_publish(size_t slot, struct thread *thread, uint32_t mask, uint32_t quantum) {
    lock_queue();
    workers[slot - 1U] = (struct parallel_worker){
        .thread = thread, .info.affinity = mask, .state = SCENE_THREAD_READY,
        .quantum = quantum
    };
    unlock_queue();
    wake_idle(mask, 0);
}

bool scene_parallel_priority(size_t slot, enum scene_thread_priority priority) {
    lock_queue();
    struct parallel_worker *w = &workers[slot - 1U];
    const bool live = w->state != SCENE_THREAD_EXITED;
    if (live) {
        w->thread->info.priority = priority;
    }
    unlock_queue();
    return live;
}

enum scene_thread_state scene_parallel_state(size_t slot) {
    lock_queue();
    const enum scene_thread_state state = workers[slot - 1U].state;
    unlock_queue();
    return state;
}

bool scene_parallel_info(size_t slot, struct scene_parallel_info *info) {
    lock_queue();
    *info = workers[slot - 1U].info;
    unlock_queue();
    return true;
}

void scene_parallel_remove(size_t slot) {
    lock_queue();
    struct parallel_worker *w = &workers[slot - 1U];
    if (w->state != SCENE_THREAD_EXITED) {
        scene_panic("Parallel worker still executing");
    }
    *w = (struct parallel_worker){0};
    unlock_queue();
}

/* BSP interrupt or in-line poll. A bit cannot be reused until its owning
 * BSP thread acknowledges the exit and reaps the slot. */
void scene_parallel_collect(void) {
    uint32_t bits = __atomic_exchange_n(&completed, 0, __ATOMIC_ACQUIRE);
    for (size_t i = 0; bits; ++i, bits >>= 1U) {
        if (bits & 1U) {
            scene_parallel_complete(i + 1U);
        }
    }
}

/* Each AP pulls directly from the shared ready set. A pass visits a slot
 * at most once. Even under sustained load every fourth pass admits LOW.
 * A CPU with a narrow affinity mask cannot run up a global virtual clock
 * that starves new work on a different CPU. */
static struct parallel_worker *choose(size_t cpu) {
    static const enum scene_thread_priority threshold[] = {
        SCENE_THREAD_PRIORITY_LOW, SCENE_THREAD_PRIORITY_HIGH,
        SCENE_THREAD_PRIORITY_NORMAL, SCENE_THREAD_PRIORITY_HIGH
    };
    struct dispatcher *d = &dispatchers[cpu];
    for (size_t n = 0; n < SLOTS * 4U; ++n) {
        const size_t index = d->cursor++ % SLOTS;
        const size_t phase = ((d->cursor - 1U) / SLOTS) % 4U;
        struct parallel_worker *w = &workers[index];
        if (w->state != SCENE_THREAD_READY || !(w->info.affinity & BIT(cpu)) ||
                w->thread->info.priority < threshold[phase]) {
            continue;
        }
        w->state = SCENE_THREAD_RUNNING;
        if (w->info.last_cpu && w->info.last_cpu != cpu) {
            ++w->info.migrations;
        }
        w->info.executed_on |= BIT(cpu);
        w->info.last_cpu = (uint32_t)cpu;
        ++w->info.dispatches;
        w->thread->ticks_left = w->quantum;
        return w;
    }
    return 0;
}

/* AP idle loop calls this with IF clear before its atomic STI/HLT. */
bool scene_parallel_dispatch(size_t cpu) {
    if (!(scene_thread_parallel_cpus() & BIT(cpu))) {
        return false;
    }
    struct dispatcher *d = &dispatchers[cpu];
    lock_queue();
    struct parallel_worker *w = choose(cpu);
    __atomic_store_n(&d->running, w != 0, __ATOMIC_RELEASE);
    unlock_queue();
    if (!w) {
        if (d->armed) {
            scene_arch_local_timer_stop();
            d->armed = false;
        }
        return false;
    }
    d->active = w;
    d->deferred = d->exiting = d->blocking = d->forced = d->watchdog = false;
    if (!d->armed) {
        __atomic_store_n(&d->last_tick, scene_clock_monotonic_ns(), __ATOMIC_RELEASE);
        d->armed = scene_arch_local_timer_configure(d->reload, true, false);
    }
    scene_space_switch(w->thread->space);
    scene_arch_context_switch(&d->continuation, &w->thread->continuation);
    scene_space_switch(0);

    /* The worker stack is now inactive, including any suspended IRQ frame.
     * Publish the exit or READY transition only after all worker writes. */
    scene_arch_store_fence();
    d->active = 0;
    const size_t index = (size_t)(w - workers);
    lock_queue();
    const uint32_t mask = w->info.affinity;
    if (d->watchdog) {
        ++w->info.watchdog_ticks;
    }
    if (d->forced) {
        if (d->deferred) {
            ++w->info.deferred_switches;
        } else {
            ++w->info.timer_switches;
        }
    }
    const bool sleep = d->blocking && !w->wake_pending;
    w->wake_pending = false;
    w->state = d->exiting ? SCENE_THREAD_EXITED :
        (sleep ? SCENE_THREAD_BLOCKED : SCENE_THREAD_READY);
    unlock_queue();
    if (d->exiting) {
        (void)__atomic_fetch_or(&completed, BIT(index), __ATOMIC_RELEASE);
        scene_arch_kick_cpu(0);
    } else if (!sleep) {
        wake_idle(mask, cpu);
    }
    return true;
}

void scene_parallel_start(void) {
    struct thread *thread = scene_parallel_current(scene_cpu_current());
    if (!thread || !thread->entry) {
        scene_panic("Invalid AP continuation");
    }
    scene_arch_interrupts_restore(thread->initial_interrupt_state);
    thread->entry(thread->context);
    scene_thread_exit();
}

/* The wait lock precedes the run queue lock. No run queue holder
 * acquires a wait lock. If a remote wake wins the enqueue-to-switch
 * race, the outgoing dispatcher observes wake_pending under its lock. */
void scene_parallel_wake(size_t slot) {
    lock_queue();
    struct parallel_worker *w = &workers[slot - 1U];
    uint32_t mask = 0;
    if (w->state == SCENE_THREAD_BLOCKED) {
        w->state = SCENE_THREAD_READY;
        mask = w->info.affinity;
    } else if (w->state == SCENE_THREAD_RUNNING && !w->wake_pending) {
        w->wake_pending = true;
    } else {
        scene_panic("Unmatched AP wake");
    }
    unlock_queue();
    if (mask) {
        wake_idle(mask, scene_cpu_current());
    }
}

void scene_parallel_service(void) {
    /* Return the whole continuation to the BSP using the same inactive
     * stack notification as worker completion. Never reap it here. */
    scene_parallel_suspend(true);
}

void scene_parallel_block(void) {
    dispatchers[scene_cpu_current()].blocking = true;
    scene_parallel_suspend(false);
}

void scene_parallel_suspend(bool exiting) {
    struct dispatcher *d = &dispatchers[scene_cpu_current()];
    if (!d->active || d->active->thread->preempt_depth || scene_arch_interrupts_enabled()) {
        scene_panic("Unsafe AP context switch");
    }
    d->exiting = exiting;
    scene_arch_context_switch(&d->active->thread->continuation, &d->continuation);
    /* The continuation may now be on a different processor. */
}

bool scene_thread_set_affinity(uint32_t affinity) {
    if (!affinity || (affinity & ~scene_thread_parallel_cpus()) || !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t flags = scene_arch_interrupts_save();
    const size_t cpu = scene_cpu_current();
    struct parallel_worker *w = dispatchers[cpu].active;
    const bool valid = w && w->thread->preempt_depth == 0;
    if (valid) {
        lock_queue();
        w->info.affinity = affinity;
        unlock_queue();
        if (!(affinity & BIT(cpu))) {
            scene_parallel_suspend(false);
        }
    }
    scene_arch_interrupts_restore(flags);
    return valid;
}

/* The caller owns this array until every started worker has joined.
 * Fallback only covers indices for which publication failed. */
struct slice {
    scene_cpu_job work;
    void *context;
    scene_thread_id id;
    size_t index;
};

static void run_slice(void *context) {
    const struct slice *slice = context;
    slice->work(slice->index, slice->context);
}

size_t scene_thread_parallel_for(scene_cpu_job work, void *context) {
    if (!work || scene_cpu_current() != 0 || !scene_arch_interrupts_enabled() ||
        scene_thread_current() <= 1U || scene_thread_preempt_depth()) {
        return 0;
    }
    struct slice slices[SCENE_BOOT_MAX_CPUS];
    const size_t count = scene_cpu_count();
    size_t used = 1;
    for (size_t i = 1; i < count; ++i) {
        slices[i] = (struct slice){.work = work, .context = context, .index = i};
        if (scene_thread_create_parallel(run_slice, &slices[i], SCENE_THREAD_PRIORITY_NORMAL,
                BIT(i), &slices[i].id)) {
            ++used;
        }
    }
    work(0, context);
    scene_arch_store_fence();
    for (size_t i = 1; i < count; ++i) {
        if (!slices[i].id) {
            work(i, context);
            continue;
        }
        enum scene_wait_result result;
        do {
            result = scene_thread_join_until(slices[i].id, SCENE_WAIT_FOREVER);
        } while (result == SCENE_WAIT_CANCELLED);
        if (result != SCENE_WAIT_SATISFIED) {
            scene_panic("Parallel slice join lost");
        }
    }
    scene_arch_store_fence();
    return used;
}

/* Interrupt return, after EOI. A broadcast job requests an immediate
 * dispatch so it can run even when the current worker never yields. */
void scene_parallel_tick(size_t cpu, bool job, bool local_timer) {
    struct dispatcher *d = &dispatchers[cpu];
    if (!d->active) {
        return;
    }
    if (local_timer && !d->armed) {
        d->armed = scene_arch_local_timer_configure(d->reload, true, false);
    }
    const uint64_t now = scene_clock_monotonic_ns();
    if (!local_timer && !job &&
        now - __atomic_load_n(&d->last_tick, __ATOMIC_ACQUIRE) < WATCHDOG_NS) {
        return;
    }
    if (!local_timer && !job) {
        d->watchdog = true;
        d->armed = scene_arch_local_timer_configure(d->reload, true, false);
    }
    if (!job) {
        __atomic_store_n(&d->last_tick, now, __ATOMIC_RELEASE);
    }
    struct thread *t = d->active->thread;
    if (job) {
        t->ticks_left = 0;
    } else if (t->ticks_left) {
        --t->ticks_left;
    }
    if (!t->ticks_left) {
        d->forced = !job;
        if (!t->preempt_depth) {
            scene_parallel_suspend(false);
        } else {
            d->deferred = true;
        }
    }
}

void scene_parallel_defer_end(void) {
    struct dispatcher *d = &dispatchers[scene_cpu_current()];
    if (d->active && d->deferred && !d->active->thread->preempt_depth) {
        scene_parallel_suspend(false);
    }
}

/* The BSP's independent PIT keeps even a stalled AP timer preemptible.
 * Recheck the age in the work IPI to ignore delayed notifications. */
void scene_parallel_watchdog(void) {
    const uint32_t mask = scene_thread_parallel_cpus();
    uint64_t now = 0;
    for (size_t i = 1; mask && i < scene_cpu_count(); ++i) {
        struct dispatcher *d = &dispatchers[i];
        if (!(mask & BIT(i)) || !__atomic_load_n(&d->running, __ATOMIC_ACQUIRE)) {
            continue;
        }
        const uint64_t last = __atomic_load_n(&d->last_tick, __ATOMIC_ACQUIRE);
        if (!now) {
            now = scene_clock_monotonic_ns();
        }
        if (now > last && now - last >= WATCHDOG_NS) {
            scene_arch_kick_cpu(i);
        }
    }
}
