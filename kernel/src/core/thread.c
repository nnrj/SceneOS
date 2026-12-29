#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/thread.h>
#include <scene/timer.h>
#include <scene/timer_queue.h>

#include "thread_internal.h"
#include "thread_private.h"
#if defined(SCENEOS_SMP_SELF_TEST)
#include "../tests/smp.h"
#endif
#include "local_timer_internal.h"
#include "../memory/space_internal.h"

#define SCENE_THREAD_SLOTS (SCENE_THREAD_CAPACITY + 1U)
#define SCENE_THREAD_STACK_REGION UINT64_C(0xffffc10000000000)
#define SCENE_THREAD_STACK_PAGES (SCENE_THREAD_STACK_SIZE / SCENE_PAGE_SIZE)
#define SCENE_THREAD_STACK_STRIDE (SCENE_THREAD_STACK_SIZE + 2U * SCENE_PAGE_SIZE)

/* Keep continuations and embedded wait links at stable addresses even if a
 * different worker grows or shrinks the table while this thread is asleep. */
#define GROUP_SIZE SCENE_THREAD_INITIAL_CAPACITY
_Static_assert(SCENE_THREAD_CAPACITY % GROUP_SIZE == 0, "Incomplete thread group");
static struct thread bootstrap;
static struct thread initial_workers[GROUP_SIZE];
static struct thread *groups[SCENE_THREAD_CAPACITY / GROUP_SIZE];
static size_t worker_capacity;
static bool initialized;
static bool in_idle;
static size_t current_slot;
static struct thread *pending_export;
static struct thread *local_thread(void);
static size_t thread_count;
static scene_thread_id next_id;
static struct scene_preemption_info preemption;
static struct scene_wait_queue sleepers;

/* One pass visits each eligible slot at most once, then returns to bootstrap.
 * Phase zero admits every READY worker, even under continuous high load. */
static const enum scene_thread_priority minimum_priority[] = {
    SCENE_THREAD_PRIORITY_LOW, SCENE_THREAD_PRIORITY_HIGH,
    SCENE_THREAD_PRIORITY_NORMAL, SCENE_THREAD_PRIORITY_HIGH
};
#define PHASE_COUNT (sizeof(minimum_priority) / sizeof(minimum_priority[0]))
static size_t phase;

/* Only slots 0 through worker_capacity are addressable. */
static struct thread *thread_at(size_t slot) {
    if (slot == 0) {
        return &bootstrap;
    }
    const size_t index = slot - 1U;
    return &groups[index / GROUP_SIZE][index % GROUP_SIZE];
}

/* Called with IF clear after all other fallible creation steps. Free slots
 * expose only identity and state. The heap does not promise zeroed memory. */
static bool grow_workers(void) {
    struct thread *group = scene_heap_allocate(sizeof(initial_workers), _Alignof(struct thread));
    if (group == 0) {
        return false;
    }
    for (size_t i = 0; i < GROUP_SIZE; ++i) {
        group[i].info = (struct scene_thread_info){0};
    }
    groups[worker_capacity / GROUP_SIZE] = group;
    worker_capacity += GROUP_SIZE;
    return true;
}

/* Never move live records. Reclaim consecutive empty groups at the end. */
static void trim_workers(void) {
    while (worker_capacity > GROUP_SIZE) {
        const size_t last = worker_capacity / GROUP_SIZE - 1U;
        for (size_t i = 0; i < GROUP_SIZE; ++i) {
            if (groups[last][i].info.id != 0) {
                return;
            }
        }
        if (!scene_heap_free(groups[last])) {
            scene_panic("Thread group release failed");
        }
        groups[last] = 0;
        worker_capacity -= GROUP_SIZE;
    }
}

static uintptr_t stack_guard(size_t slot) {
    return (uintptr_t)(SCENE_THREAD_STACK_REGION +
        (slot - 1U) * SCENE_THREAD_STACK_STRIDE);
}

static size_t find_slot(scene_thread_id id) {
    if (id != 0) {
        for (size_t slot = 0; slot <= worker_capacity; ++slot) {
            if (thread_at(slot)->info.id == id) {
                return slot;
            }
        }
    }
    return SCENE_THREAD_SLOTS;
}

/* Serialize condition checks, FIFO links and terminal wake decisions across
 * CPUs. IRQs stay masked. Predicates may notify another queue (e.g. IPC),
 * so a nested operation on the same CPU reuses the outer ticket. Only
 * linked records are exposed to peers, never the growable group table. */
static uint32_t next_wait_ticket, serving_wait_ticket;
static uint32_t wait_depth[SCENE_BOOT_MAX_CPUS];
static struct thread *waiting[SCENE_THREAD_SLOTS];
static uint32_t bsp_notifications;
static unsigned finite_waits;
static unsigned finite_ap_waits;

static void lock_waits(void) {
    if (wait_depth[scene_cpu_current()]++ != 0) {
        return;
    }
    const uint32_t ticket = __atomic_fetch_add(&next_wait_ticket, 1U, __ATOMIC_RELAXED);
    while (__atomic_load_n(&serving_wait_ticket, __ATOMIC_ACQUIRE) != ticket) {
        scene_arch_poll_invalidation();
        scene_arch_cpu_relax();
    }
}

static void unlock_waits(void) {
    if (--wait_depth[scene_cpu_current()] == 0) {
        (void)__atomic_fetch_add(&serving_wait_ticket, 1U, __ATOMIC_RELEASE);
    }
}

uint64_t scene_condition_lock(void) {
    const uint64_t state = scene_arch_interrupts_save();
    lock_waits();
    return state;
}

void scene_condition_unlock(uint64_t state) {
    unlock_waits();
    scene_arch_interrupts_restore(state);
}

/* Only the BSP touches join ownership, thread groups and its READY list.
 * A remote wake may precede the BSP stack switch. The pending IPI cannot
 * run there until the switch has committed with IF clear. */
static void accept_notifications(void) {
    while (bsp_notifications) {
        const size_t slot = (size_t)__builtin_ctz(bsp_notifications) + 1U;
        bsp_notifications &= bsp_notifications - 1U;
        struct thread *thread = thread_at(slot);
        if (thread->info.state != SCENE_THREAD_BLOCKED || thread->parallel) {
            scene_panic("Unexpected BSP wait notification");
        }
        if (thread->joining && thread->wake_reason != WAKE_RECHECK) {
            thread_at(thread->joining)->claimed = false;
            thread->joining = 0;
        }
        thread->info.state = SCENE_THREAD_READY;
    }
}

void scene_thread_on_wait_ipi(void) {
    lock_waits();
    accept_notifications();
    unlock_waits();
}

/* Detach before publication. No access to an AP continuation after wake. */
static void unblock(size_t slot, enum wake_reason reason) {
    struct thread *thread = waiting[slot];
    struct scene_wait_queue *queue = thread->wait_queue;
    if (thread->wait_previous) {
        waiting[thread->wait_previous]->wait_next = thread->wait_next;
    } else {
        queue->head = thread->wait_next;
    }
    if (thread->wait_next) {
        waiting[thread->wait_next]->wait_previous = thread->wait_previous;
    } else {
        queue->tail = thread->wait_previous;
    }
    if (thread->deadline_ns != SCENE_WAIT_FOREVER) {
        --finite_waits;
        if (thread->parallel) {
            (void)__atomic_fetch_sub(&finite_ap_waits, 1U, __ATOMIC_RELAXED);
        }
    }
    waiting[slot] = 0;
    thread->wait_queue = 0;
    thread->wait_previous = 0;
    thread->wait_next = 0;
    thread->wake_reason = reason;
    if (thread->parallel) {
        scene_parallel_wake(slot);
    } else {
        bsp_notifications |= UINT32_C(1) << (slot - 1U);
        if (scene_cpu_current()) {
            scene_arch_kick_cpu(0);
        } else {
            accept_notifications();
        }
    }
}

static void expire_locked(void) {
    if (scene_cpu_current() == 0) {
        accept_notifications();
    }
    if (!finite_waits) {
        return;
    }
    const uint64_t now = scene_clock_monotonic_ns();
    for (size_t slot = 1; slot < SCENE_THREAD_SLOTS; ++slot) {
        const struct thread *thread = waiting[slot];
        if (thread && thread->deadline_ns != SCENE_WAIT_FOREVER && thread->deadline_ns <= now) {
            unblock(slot, WAKE_TIMEOUT);
        }
    }
}

static void expire_waits(void) {
    lock_waits();
    expire_locked();
    unlock_waits();
}

/* An AP sleeper may be the only finite waiter while the BSP has a long
 * nonpreemptible job. Keep expiry independent of BSP context switches. */
void scene_thread_on_wait_tick(void) {
    if (__atomic_load_n(&finite_ap_waits, __ATOMIC_RELAXED)) {
        expire_waits();
    }
}

static size_t first_ready(size_t start, enum scene_thread_priority minimum) {
    for (size_t slot = start; slot <= worker_capacity; ++slot) {
        const struct thread *thread = thread_at(slot);
        if (thread->info.state == SCENE_THREAD_READY && thread->info.priority >= minimum) {
            return slot;
        }
    }
    return 0;
}

/* Only a dispatch may advance the phase. Idle probes must not consume it. */
static size_t next_ready(void) {
    expire_waits();
    size_t next = first_ready(current_slot + 1U, minimum_priority[phase]);
    if (current_slot == 0) {
        /* Skip empty passes instead of sleeping with runnable workers. */
        while (next == 0 && phase != 0) {
            phase = (phase + 1U) % PHASE_COUNT;
            next = first_ready(1, minimum_priority[phase]);
        }
    } else if (next == 0) {
        phase = (phase + 1U) % PHASE_COUNT;
    }
    return next;
}

/* IF stays clear across this call. It returns only when this continuation is
 * selected again; its caller owns IF restoration and any condition recheck. */
static void switch_to(size_t next, enum scene_thread_state previous_state) {
    struct thread *previous = thread_at(current_slot);
    struct thread *selected = thread_at(next);
    previous->info.state = previous_state;
    selected->info.state = SCENE_THREAD_RUNNING;
    selected->ticks_left = preemption.quantum_ticks;
    current_slot = next;
    scene_space_switch(selected->space);
    scene_arch_context_switch(&previous->continuation, &selected->continuation);
    /* Export always switches to the already suspended bootstrap worker.
     * The resumed call may also belong to an AP. Never inspect BSP state
     * from a migrated continuation. */
    if (scene_cpu_current() == 0 && pending_export) {
        struct thread *out = pending_export;
        pending_export = 0;
        if (current_slot || out == previous) {
            scene_panic("Process export missed bootstrap");
        }
        scene_parallel_publish(out->slot, out, out->user_mask & scene_thread_parallel_cpus(),
            preemption.quantum_ticks);
    }
}

static void release_stack(uintptr_t bottom, size_t pages) {
    for (size_t index = 0; index < pages; ++index) {
        uint64_t physical;
        if (!scene_paging_unmap(bottom + index * SCENE_PAGE_SIZE, &physical) ||
            !scene_physical_free(physical)) {
            scene_panic("Thread stack release failed");
        }
    }
}

static _Noreturn void thread_start(void) {
    struct thread *thread = thread_at(current_slot);
    if (current_slot == 0 || thread->info.state != SCENE_THREAD_RUNNING ||
        thread->entry == 0) {
        scene_panic("Invalid initial thread continuation");
    }
    scene_arch_interrupts_restore(thread->initial_interrupt_state);
    thread->entry(thread->context);
    scene_thread_exit();
}

bool scene_thread_init(void) {
    if (initialized || !scene_arch_interrupts_enabled() || !scene_paging_is_owned()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    /* Reserve this range by convention until the VM layer has reservations. */
    for (size_t slot = 1; slot < SCENE_THREAD_SLOTS; ++slot) {
        for (size_t page = 0; page < SCENE_THREAD_STACK_PAGES + 2U; ++page) {
            uint64_t physical;
            if (scene_paging_translate(stack_guard(slot) + page * SCENE_PAGE_SIZE,
                    &physical)) {
                scene_arch_interrupts_restore(state);
                return false;
            }
        }
    }
    if (!scene_arch_context_init()) {
        scene_arch_interrupts_restore(state);
        return false;
    }
    groups[0] = initial_workers;
    worker_capacity = GROUP_SIZE;
    bootstrap.info = (struct scene_thread_info){
        .id = 1, .state = SCENE_THREAD_RUNNING, .priority = SCENE_THREAD_PRIORITY_NORMAL
    };
    current_slot = 0;
    next_id = 2;
    thread_count = 1;
    initialized = true;
    scene_arch_interrupts_restore(state);
    return true;
}

bool scene_thread_create(scene_thread_entry entry, void *context, scene_thread_id *id) {
    return scene_thread_create_with_priority(entry, context, SCENE_THREAD_PRIORITY_NORMAL, id);
}

static bool valid_priority(enum scene_thread_priority priority) {
    return priority >= SCENE_THREAD_PRIORITY_LOW && priority <= SCENE_THREAD_PRIORITY_HIGH;
}

static bool create_worker(
    struct scene_space *space, scene_thread_entry entry, void *context,
    enum scene_thread_priority priority, scene_thread_id *id, uint64_t state, bool process_owned, uint32_t affinity
) {
    size_t slot = 1;
    while (slot <= worker_capacity && thread_at(slot)->info.id != 0) {
        ++slot;
    }
    if (slot == SCENE_THREAD_SLOTS || next_id == 0) {
        return false;
    }
    const uintptr_t bottom = stack_guard(slot) + SCENE_PAGE_SIZE;
    uint64_t physical;
    if (scene_paging_translate(stack_guard(slot), &physical) ||
        scene_paging_translate(bottom + SCENE_THREAD_STACK_SIZE, &physical)) {
        return false;
    }
    for (size_t page = 0; page < SCENE_THREAD_STACK_PAGES; ++page) {
        if (!scene_paging_map_new(bottom + page * SCENE_PAGE_SIZE, SCENE_PAGE_WRITABLE)) {
            release_stack(bottom, page);
            return false;
        }
    }
    struct scene_arch_context continuation;
    if (!scene_arch_context_prepare(&continuation, bottom, SCENE_THREAD_STACK_SIZE,
            affinity ? scene_parallel_start : thread_start) || (slot > worker_capacity && !grow_workers())) {
        release_stack(bottom, SCENE_THREAD_STACK_PAGES);
        return false;
    }
    struct thread *created = thread_at(slot);
    created->continuation = continuation;
    created->space = space;
    created->info = (struct scene_thread_info){
        .id = next_id,
        .state = affinity ? SCENE_THREAD_RUNNING : SCENE_THREAD_READY,
        .priority = priority,
        .stack_bottom = bottom,
        .stack_top = bottom + SCENE_THREAD_STACK_SIZE
    };
    created->entry = entry;
    created->context = context;
    created->initial_interrupt_state = state;
    created->slot = slot;
    created->preempt_depth = 0;
    created->wait_queue = 0;
    created->wait_previous = 0;
    created->wait_next = 0;
    created->join_waiters = (struct scene_wait_queue){0};
    created->joining = 0;
    created->claimed = false;
    const struct thread *parent = thread_at(current_slot);
    created->user_mask = !process_owned ? 0 :
        (parent->process_owned ? parent->user_mask : scene_thread_user_cpus());
    created->process_owned = process_owned;
    created->parallel = affinity != 0;
    *id = next_id++;
    ++thread_count;
    if (affinity) {
        scene_parallel_publish(slot, created, affinity, preemption.quantum_ticks);
    }
    return true;
}

static bool create_in_space(
    scene_space_id space, scene_thread_entry entry, void *context,
    enum scene_thread_priority priority, scene_thread_id *id, bool process_owned
) {
    if (!initialized || scene_cpu_current() != 0 || entry == 0 || id == 0 || !valid_priority(priority) ||
        !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    struct scene_space *pinned = space == SCENE_KERNEL_SPACE ? 0 : scene_space_pin(space);
    const bool created = (space == SCENE_KERNEL_SPACE || pinned != 0) &&
        create_worker(pinned, entry, context, priority, id, state, process_owned, 0);
    if (!created) {
        scene_space_unpin(pinned);
    }
    scene_arch_interrupts_restore(state);
    return created;
}

bool scene_thread_create_in_space(
    scene_space_id space, scene_thread_entry entry, void *context,
    enum scene_thread_priority priority, scene_thread_id *id
) {
    return create_in_space(space, entry, context, priority, id, false);
}

bool scene_thread_create_process(scene_space_id space, scene_thread_entry entry,
    void *context, scene_thread_id *id) {
    return space != SCENE_KERNEL_SPACE &&
        create_in_space(space, entry, context, SCENE_THREAD_PRIORITY_NORMAL, id, true);
}

bool scene_thread_create_with_priority(
    scene_thread_entry entry, void *context, enum scene_thread_priority priority,
    scene_thread_id *id
) {
    return scene_thread_create_in_space(SCENE_KERNEL_SPACE, entry, context, priority, id);
}

bool scene_thread_create_parallel(scene_thread_entry entry, void *context,
        enum scene_thread_priority priority, uint32_t affinity, scene_thread_id *id) {
    if (!initialized || scene_cpu_current() != 0 || !entry || !id ||
        !valid_priority(priority) || !affinity || (affinity & ~scene_thread_parallel_cpus()) ||
        !preemption.quantum_ticks || !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const bool created = create_worker(0, entry, context, priority, id, state, false, affinity);
    scene_arch_interrupts_restore(state);
    return created;
}

bool scene_thread_get_parallel_info(scene_thread_id id, struct scene_parallel_info *info) {
    if (!initialized || !info || scene_cpu_current() != 0) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const size_t slot = find_slot(id);
    const bool ok = slot && slot != SCENE_THREAD_SLOTS && thread_at(slot)->parallel &&
        scene_parallel_info(slot, info);
    scene_arch_interrupts_restore(state);
    return ok;
}

void scene_parallel_complete(size_t slot) {
    struct thread *target = thread_at(slot);
    if (!target->parallel || target->info.state != SCENE_THREAD_RUNNING) {
        scene_panic("Invalid parallel completion");
    }
    if (target->process_owned) {
        /* An AP returns an intact syscall or exception frame to its owner.
         * Exit and orphan collection always execute later on the BSP. */
        struct scene_parallel_info info;
        (void)scene_parallel_info(slot, &info);
        scene_parallel_remove(slot);
        target->parallel = false;
        target->info.state = SCENE_THREAD_READY;
        ++preemption.user_returns;
        preemption.user_ap_slices += info.timer_switches;
        preemption.user_ap_migrations += info.migrations;
        preemption.user_cpu_mask |= info.executed_on;
        return;
    }
    target->info.state = SCENE_THREAD_EXITED;
    if (target->claimed) {
        (void)scene_wait_queue_wake_one(&target->join_waiters);
    }
}

bool scene_thread_set_priority(scene_thread_id id, enum scene_thread_priority priority) {
    if (!initialized || scene_cpu_current() != 0 || !valid_priority(priority) || !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const size_t slot = find_slot(id);
    bool valid = slot != 0 && slot != SCENE_THREAD_SLOTS &&
        thread_at(slot)->info.state != SCENE_THREAD_EXITED;
    if (valid && thread_at(slot)->parallel) {
        valid = scene_parallel_priority(slot, priority);
    } else if (valid) {
        thread_at(slot)->info.priority = priority;
    }
    scene_arch_interrupts_restore(state);
    return valid;
}

static bool can_schedule(void) {
    return initialized && scene_cpu_current() == 0 && scene_arch_interrupts_enabled() &&
        thread_at(current_slot)->preempt_depth == 0;
}

static bool can_change_preemption(void) {
    return can_schedule() && current_slot == 0 && !in_idle && thread_count == 1U;
}

bool scene_thread_use_local_timer(bool enable) {
    if (!can_change_preemption() || preemption.quantum_ticks != 0) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const bool changed = scene_local_timer_claim(enable);
    scene_arch_interrupts_restore(state);
    return changed;
}

bool scene_thread_uses_local_timer(void) {
    return scene_local_timer_owned();
}

bool scene_thread_preemption_start(uint32_t quantum_ticks) {
    if (!can_change_preemption() || quantum_ticks == 0 || scene_timer_frequency() == 0 ||
        preemption.quantum_ticks != 0) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    preemption = (struct scene_preemption_info){.quantum_ticks = quantum_ticks};
    scene_arch_interrupts_restore(state);
    return true;
}

bool scene_thread_preemption_stop(void) {
    if (!can_change_preemption() || preemption.quantum_ticks == 0) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    preemption.quantum_ticks = 0;
    scene_arch_interrupts_restore(state);
    return true;
}

bool scene_thread_preemption_get_info(struct scene_preemption_info *info) {
    if (!initialized || scene_cpu_current() != 0 || info == 0) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    *info = preemption;
    scene_arch_interrupts_restore(state);
    return true;
}

/* Workers always have at least bootstrap as a runnable successor. An expired
 * slice stays at zero across nested regions until the outermost leave. */
static void rotate_worker(bool deferred) {
    const size_t next = next_ready();
    if (next == current_slot || thread_at(current_slot)->preempt_depth != 0) {
        scene_panic("Invalid preemption state");
    }
    if (deferred) {
        ++preemption.deferred_switches;
    } else {
        ++preemption.timer_switches;
    }
    switch_to(next, SCENE_THREAD_READY);
}

uint32_t scene_thread_user_cpus(void) {
    return scene_thread_parallel_cpus() | 1U;
}

uint32_t scene_thread_user_affinity(void) {
    struct thread *thread = local_thread();
    return thread && thread->process_owned ? thread->user_mask : 0;
}

bool scene_thread_user_set_affinity(uint64_t mask) {
    if (!mask || (mask & ~(uint64_t)scene_thread_user_cpus()) ||
        scene_cpu_current() || !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t flags = scene_arch_interrupts_save();
    struct thread *thread = thread_at(current_slot);
    const bool ok = thread->process_owned && !thread->preempt_depth;
    if (ok) {
        thread->user_mask = (uint32_t)mask;
    }
    scene_arch_interrupts_restore(flags);
    return ok;
}

/* A process has one private root and one kernel stack for its entire
 * lifetime. The old CPU drops CR3 and leaves the stack before another
 * dispatcher can publish the continuation. No kernel pointers cross ABI. */
static void export_user(struct thread *thread) {
    if (pending_export || thread->preempt_depth || thread->parallel ||
        !thread->process_owned || !thread->space || scene_arch_interrupts_enabled() ||
        !(thread->user_mask & scene_thread_parallel_cpus())) {
        scene_panic("Invalid user migration");
    }
    ++preemption.user_exports;
    pending_export = thread;
    thread->parallel = true;
    switch_to(0, SCENE_THREAD_RUNNING);
}

void scene_thread_user_return(void) {
    if (scene_cpu_current() == 0) {
        struct thread *thread = thread_at(current_slot);
        if (thread->process_owned && !(thread->user_mask & 1U)) {
            export_user(thread);
        }
    }
}

/* AP trap handlers must return home before touching BSP service state. */
void scene_thread_user_service(void) {
    if (scene_cpu_current()) {
        struct thread *thread = local_thread();
        if (!thread || !thread->process_owned || !thread->parallel ||
            scene_arch_interrupts_enabled()) {
            scene_panic("Invalid process service handoff");
        }
        scene_parallel_service();
        if (scene_cpu_current() || thread_at(current_slot) != thread || thread->parallel) {
            scene_panic("Process returned on wrong CPU");
        }
    }
}

void scene_thread_on_timer_return(bool from_user) {
    if (preemption.quantum_ticks == 0 || current_slot == 0) {
        return;
    }
    struct thread *thread = thread_at(current_slot);
    if (thread->ticks_left != 0) {
        --thread->ticks_left;
    }
    if (thread->ticks_left == 0 && thread->preempt_depth == 0) {
        /* The full interrupted register frame remains on this worker's stack.
         * Once selected again, unwind through the original interrupt return. */
        if (from_user && thread->process_owned &&
            (thread->user_mask & scene_thread_parallel_cpus())) {
            ++preemption.timer_switches;
            export_user(thread);
        } else {
            rotate_worker(false);
        }
    }
}

/* IF clear. The AP dispatcher and synchronous AP callbacks have no worker. */
static struct thread *local_thread(void) {
    const size_t cpu = scene_cpu_current();
    return cpu ? scene_parallel_current(cpu) : thread_at(current_slot);
}

bool scene_thread_preempt_disable(void) {
    if (!initialized || !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    struct thread *thread = local_thread();
    const bool valid = thread && thread->preempt_depth != UINT32_MAX;
    if (valid) {
        ++thread->preempt_depth;
    }
    scene_arch_interrupts_restore(state);
    return valid;
}

bool scene_thread_preempt_enable(void) {
    if (!initialized || !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    struct thread *thread = local_thread();
    const bool valid = thread && thread->preempt_depth != 0;
    if (valid) {
        --thread->preempt_depth;
        if (thread->parallel) {
            scene_parallel_defer_end();
        } else if (thread->preempt_depth == 0 && preemption.quantum_ticks != 0 &&
            current_slot != 0 && thread->ticks_left == 0) {
            rotate_worker(true);
        }
    }
    scene_arch_interrupts_restore(state);
    return valid;
}

uint32_t scene_thread_preempt_depth(void) {
    if (!initialized) {
        return 0;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const struct thread *thread = local_thread();
    const uint32_t depth = thread ? thread->preempt_depth : 0;
    scene_arch_interrupts_restore(state);
    return depth;
}

bool scene_thread_yield(void) {
    if (scene_cpu_current() != 0) {
        if (!scene_arch_interrupts_enabled()) {
            return false;
        }
        const uint64_t state = scene_arch_interrupts_save();
        struct thread *t = local_thread();
        const bool valid = t && !t->preempt_depth;
        if (valid) {
            scene_parallel_suspend(false);
        }
        scene_arch_interrupts_restore(state);
        return valid;
    }
    if (!can_schedule()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const size_t next = next_ready();
    if (next != current_slot) {
        switch_to(next, SCENE_THREAD_READY);
    }
    scene_arch_interrupts_restore(state);
    return true;
}

static uint64_t idle_deadline(void) {
    uint64_t earliest = SCENE_WAIT_FOREVER;
    (void)scene_timer_next_deadline(&earliest);
    lock_waits();
    for (size_t slot = 1; slot < SCENE_THREAD_SLOTS; ++slot) {
        const struct thread *thread = waiting[slot];
        if (thread && thread->deadline_ns < earliest) {
            earliest = thread->deadline_ns;
        }
    }
    unlock_waits();
    return earliest;
}

enum scene_idle_result scene_thread_idle_once(void) {
    if (!can_schedule() || current_slot != 0 || in_idle) {
        return SCENE_IDLE_INVALID;
    }
    in_idle = true;
    const uint64_t state = scene_arch_interrupts_save();
    expire_waits();
    const bool wait = first_ready(1, SCENE_THREAD_PRIORITY_LOW) == 0 && !scene_timer_due();
    if (wait) {
        /* No IF-enabled gap between observing empty queues and sleeping. */
        if (scene_local_timer_owned()) {
            scene_local_timer_begin_idle(idle_deadline());
        }
        scene_arch_enable_and_wait();
        (void)scene_arch_interrupts_save();
        scene_local_timer_end_idle();
        scene_arch_interrupts_restore(state);
    } else {
        scene_arch_interrupts_restore(state);
    }
    /* A callback may enqueue another immediately due item. Bound this pass
     * so it cannot starve runnable workers by continually rearming itself. */
    (void)scene_timer_run_due_limit(SCENE_TIMER_DISPATCH_BUDGET);
    const bool dispatched = scene_thread_yield();
    in_idle = false;
    if (!dispatched) {
        return SCENE_IDLE_INVALID;
    }
    return wait ? SCENE_IDLE_WOKE : SCENE_IDLE_ACTIVE;
}

_Noreturn void scene_thread_exit(void) {
    if (scene_cpu_current() != 0) {
        if (!scene_arch_interrupts_enabled()) {
            scene_panic("Exit with interrupts disabled");
        }
        (void)scene_arch_interrupts_save();
        scene_parallel_suspend(true);
        scene_panic("Exited AP worker resumed");
    }
    if (!can_schedule() || current_slot == 0) {
        scene_panic("Invalid thread exit context");
    }
    (void)scene_arch_interrupts_save();
    scene_thread_exit_locked();
}

_Noreturn void scene_thread_exit_locked(void) {
    if (!initialized || current_slot == 0 || scene_arch_interrupts_enabled() ||
        thread_at(current_slot)->preempt_depth != 0) {
        scene_panic("Invalid locked exit context");
    }
    if (thread_at(current_slot)->claimed) {
        (void)scene_wait_queue_wake_one(&thread_at(current_slot)->join_waiters);
    }
    const size_t next = next_ready();
    if (next == current_slot) {
        scene_panic("Thread exit has no runnable successor");
    }
    /* The exited stack stays mapped until another thread explicitly reaps it. */
    switch_to(next, SCENE_THREAD_EXITED);
    scene_panic("Exited thread resumed");
}

static void reap_locked(size_t slot) {
    if (thread_at(slot)->parallel) {
        scene_parallel_remove(slot);
    }
    release_stack(thread_at(slot)->info.stack_bottom, SCENE_THREAD_STACK_PAGES);
    scene_space_unpin(thread_at(slot)->space);
    thread_at(slot)->space = 0;
    /* Only the identity/state is live in a free slot; create overwrites the
     * remaining private continuation fields before publishing a fresh ID. */
    thread_at(slot)->info = (struct scene_thread_info){0};
    --thread_count;
    if (slot > worker_capacity - GROUP_SIZE) {
        trim_workers();
    }
    if (thread_count == 1U) {
        phase = 0;
    }
}

static bool reap_owned(scene_thread_id id, bool process_owned) {
    if (!initialized || scene_cpu_current() != 0 || !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const size_t slot = find_slot(id);
    scene_thread_on_wait_ipi();
    scene_parallel_collect();
    const bool ok = slot != 0 && slot != SCENE_THREAD_SLOTS && slot != current_slot &&
        thread_at(slot)->info.state == SCENE_THREAD_EXITED && !thread_at(slot)->claimed &&
        thread_at(slot)->process_owned == process_owned;
    if (ok) {
        reap_locked(slot);
    }
    scene_arch_interrupts_restore(state);
    return ok;
}

bool scene_thread_reap(scene_thread_id id) {
    return reap_owned(id, false);
}

bool scene_thread_reap_process(scene_thread_id id) {
    return reap_owned(id, true);
}

bool scene_thread_get_info(scene_thread_id id, struct scene_thread_info *info) {
    if (!initialized || scene_cpu_current() != 0 || info == 0) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const size_t slot = find_slot(id);
    scene_thread_on_wait_ipi();
    scene_parallel_collect();
    if (slot != SCENE_THREAD_SLOTS) {
        *info = thread_at(slot)->info;
        if (thread_at(slot)->parallel) {
            /* Expose EXITED only once the BSP has accepted the completion
             * bit and the slot can be reaped. */
            const enum scene_thread_state observed = scene_parallel_state(slot);
            if (observed != SCENE_THREAD_EXITED) {
                info->state = observed;
            }
        }
    }
    scene_arch_interrupts_restore(state);
    return slot != SCENE_THREAD_SLOTS;
}

scene_thread_id scene_thread_current(void) {
    if (!initialized) {
        return 0;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const struct thread *thread = local_thread();
    const scene_thread_id id = thread ? thread->info.id : 0;
    scene_arch_interrupts_restore(state);
    return id;
}

size_t scene_thread_count(void) {
    return scene_cpu_current() == 0 ? thread_count : 0;
}

size_t scene_thread_worker_capacity(void) {
    return scene_cpu_current() == 0 ? worker_capacity : 0;
}

static bool queue_valid(const struct scene_wait_queue *queue, size_t *count) {
    if (!queue) {
        return false;
    }
    size_t slot = queue->head;
    size_t last = 0;
    *count = 0;
    while (slot) {
        if (slot >= SCENE_THREAD_SLOTS || *count >= SCENE_THREAD_CAPACITY) {
            return false;
        }
        const struct thread *thread = waiting[slot];
        if (!thread || thread->wait_queue != queue || thread->wait_previous != last) {
            return false;
        }
        ++*count;
        last = slot;
        slot = thread->wait_next;
    }
    return queue->tail == last;
}

/* IF clear with the wait lock held on entry and return. The lock is never
 * held across a context switch. A racing wake after enqueue but before the
 * switch is consumed by the outgoing AP dispatcher or pending BSP IPI. */
static enum wake_reason block_locked(struct scene_wait_queue *queue, uint64_t deadline_ns) {
    struct thread *thread = local_thread();
    const size_t slot = thread->slot;
    const size_t next = thread->parallel ? 0 : next_ready();
    if ((!thread->parallel && next == current_slot) || waiting[slot] ||
        wait_depth[scene_cpu_current()] != 1U) {
        scene_panic("Invalid wait transition");
    }
    waiting[slot] = thread;
    thread->deadline_ns = deadline_ns;
    thread->wait_queue = queue;
    thread->wait_previous = queue->tail;
    thread->wait_next = 0;
    if (queue->tail) {
        waiting[queue->tail]->wait_next = slot;
    } else {
        queue->head = slot;
    }
    queue->tail = slot;
    if (deadline_ns != SCENE_WAIT_FOREVER) {
        ++finite_waits;
        if (thread->parallel) {
            (void)__atomic_fetch_add(&finite_ap_waits, 1U, __ATOMIC_RELAXED);
        }
    }
    unlock_waits();
#if defined(SCENEOS_SMP_SELF_TEST)
    scene_test_wait_gap(queue);
#endif
    if (thread->parallel) {
        if (deadline_ns != SCENE_WAIT_FOREVER) {
            scene_arch_kick_cpu(0);
        }
        scene_parallel_block();
    } else {
        switch_to(next, SCENE_THREAD_BLOCKED);
    }
    lock_waits();
    return thread->wake_reason;
}

bool scene_thread_bootstrap(void) {
    return can_schedule() && !current_slot && !in_idle;
}

bool scene_thread_can_wait(void) {
    if (!initialized || !scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const struct thread *thread = local_thread();
    const bool valid = thread && thread->slot && !thread->preempt_depth;
    scene_arch_interrupts_restore(state);
    return valid;
}

enum scene_wait_result scene_thread_sleep_until(uint64_t deadline_ns) {
    if (!scene_thread_can_wait() || !scene_clock_ready() || deadline_ns == SCENE_WAIT_FOREVER) {
        return SCENE_WAIT_INVALID;
    }
    const uint64_t state = scene_arch_interrupts_save();
    lock_waits();
    enum scene_wait_result result = SCENE_WAIT_SATISFIED;
    if (scene_clock_monotonic_ns() < deadline_ns &&
        block_locked(&sleepers, deadline_ns) == WAKE_CANCEL) {
        result = SCENE_WAIT_CANCELLED;
    }
    unlock_waits();
    scene_arch_interrupts_restore(state);
    return result;
}

static enum scene_wait_result join_locked(size_t slot, uint64_t deadline_ns) {
    if (slot == 0 || slot == SCENE_THREAD_SLOTS || slot == current_slot) {
        return SCENE_WAIT_INVALID;
    }
    scene_thread_on_wait_ipi();
    scene_parallel_collect();
    expire_waits();
    struct thread *target = thread_at(slot);
    if (target->process_owned || target->claimed) {
        return SCENE_WAIT_INVALID;
    }
    if (target->info.state != SCENE_THREAD_EXITED) {
        for (size_t link = target->joining; link; link = thread_at(link)->joining) {
            if (link == current_slot) {
                return SCENE_WAIT_INVALID;
            }
        }
        if (deadline_ns != SCENE_WAIT_FOREVER && scene_clock_monotonic_ns() >= deadline_ns) {
            return SCENE_WAIT_TIMED_OUT;
        }
        target->claimed = true;
        thread_at(current_slot)->joining = slot;
        lock_waits();
        const enum wake_reason reason = block_locked(&target->join_waiters, deadline_ns);
        unlock_waits();
        if (reason != WAKE_RECHECK) {
            return reason == WAKE_TIMEOUT ? SCENE_WAIT_TIMED_OUT : SCENE_WAIT_CANCELLED;
        }
        /* Exit is the only notifier. The claim protects the slot through
         * the scheduling delay between READY and actually reaping it. */
        if (!target->claimed || target->info.state != SCENE_THREAD_EXITED) {
            scene_panic("Invalid join notification");
        }
        thread_at(current_slot)->joining = 0;
    }
    reap_locked(slot);
    return SCENE_WAIT_SATISFIED;
}

enum scene_wait_result scene_thread_join_until(scene_thread_id id, uint64_t deadline_ns) {
    if (!can_schedule() || !current_slot ||
        (deadline_ns != SCENE_WAIT_FOREVER && !scene_clock_ready())) {
        return SCENE_WAIT_INVALID;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const enum scene_wait_result result = join_locked(find_slot(id), deadline_ns);
    scene_arch_interrupts_restore(state);
    return result;
}

bool scene_thread_join(scene_thread_id id) {
    return scene_thread_join_until(id, SCENE_WAIT_FOREVER) == SCENE_WAIT_SATISFIED;
}

bool scene_thread_wait(
    struct scene_wait_queue *queue, scene_thread_condition condition, void *context
) {
    return scene_thread_wait_until(queue, condition, context, SCENE_WAIT_FOREVER)
        == SCENE_WAIT_SATISFIED;
}

enum scene_wait_result scene_thread_wait_until(
    struct scene_wait_queue *queue, scene_thread_condition condition,
    void *context, uint64_t deadline_ns
) {
    if (!scene_thread_can_wait() || condition == 0 ||
        (deadline_ns != SCENE_WAIT_FOREVER && !scene_clock_ready())) {
        return SCENE_WAIT_INVALID;
    }
    const uint64_t state = scene_arch_interrupts_save();
    lock_waits();
    size_t count;
    if (!queue_valid(queue, &count)) {
        unlock_waits();
        scene_arch_interrupts_restore(state);
        return SCENE_WAIT_INVALID;
    }
    enum scene_wait_result result = SCENE_WAIT_SATISFIED;
    while (!condition(context)) {
        if (deadline_ns != SCENE_WAIT_FOREVER && scene_clock_monotonic_ns() >= deadline_ns) {
            result = SCENE_WAIT_TIMED_OUT;
            break;
        }
        const enum wake_reason reason = block_locked(queue, deadline_ns);
        /* Cancellation and expiry must never consume a later resource. */
        if (reason != WAKE_RECHECK) {
            result = reason == WAKE_TIMEOUT
                ? SCENE_WAIT_TIMED_OUT : SCENE_WAIT_CANCELLED;
            break;
        }
    }
    unlock_waits();
    scene_arch_interrupts_restore(state);
    return result;
}

bool scene_thread_cancel_wait(scene_thread_id id) {
    if (!initialized || !id) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    lock_waits();
    expire_locked();
    bool cancelled = false;
    for (size_t slot = 1; slot < SCENE_THREAD_SLOTS; ++slot) {
        if (waiting[slot] && waiting[slot]->info.id == id) {
            unblock(slot, WAKE_CANCEL);
            cancelled = true;
            break;
        }
    }
    unlock_waits();
    scene_arch_interrupts_restore(state);
    return cancelled;
}

static size_t notify_waiters(struct scene_wait_queue *queue, bool all) {
    if (!initialized) {
        return 0;
    }
    const uint64_t state = scene_arch_interrupts_save();
    lock_waits();
    size_t count;
    size_t notified = 0;
    if (queue_valid(queue, &count) && count != 0) {
        expire_locked();
        while (queue->head != 0) {
            unblock(queue->head, WAKE_RECHECK);
            ++notified;
            if (!all) {
                break;
            }
        }
    }
    unlock_waits();
    scene_arch_interrupts_restore(state);
    return notified;
}

bool scene_wait_queue_wake_one(struct scene_wait_queue *queue) {
    return notify_waiters(queue, false) != 0;
}

size_t scene_wait_queue_wake_all(struct scene_wait_queue *queue) {
    return notify_waiters(queue, true);
}

size_t scene_wait_queue_pending(const struct scene_wait_queue *queue) {
    if (!initialized) {
        return 0;
    }
    const uint64_t state = scene_arch_interrupts_save();
    lock_waits();
    size_t count;
    const bool valid = queue_valid(queue, &count);
    unlock_waits();
    scene_arch_interrupts_restore(state);
    return valid ? count : 0;
}
