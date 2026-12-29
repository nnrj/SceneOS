#ifndef SCENE_THREAD_H
#define SCENE_THREAD_H

#include <scene/address_space.h>
#include <scene/cpu.h>
#include <scene/wait.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Provisioned in groups up to this hard limit, excluding bootstrap. */
#define SCENE_THREAD_INITIAL_CAPACITY 8U
#define SCENE_THREAD_CAPACITY 32U
#define SCENE_THREAD_STACK_SIZE (32U * 1024U)

typedef uint64_t scene_thread_id;
typedef void (*scene_thread_entry)(void *context);
/* Called with IF clear; must not block, yield, or enable interrupts. */
typedef bool (*scene_thread_condition)(void *context);

/* Initialize to {0}; fields are private slot links, never copy a live queue.
 * Keep the queue and condition context alive until all waiters finish. */
struct scene_wait_queue {
    size_t head;
    size_t tail;
};

enum scene_thread_state {
    SCENE_THREAD_READY = 1,
    SCENE_THREAD_RUNNING,
    SCENE_THREAD_EXITED,
    SCENE_THREAD_BLOCKED
};

/* Dispatch opportunities per four passes, independent of slice length. */
enum scene_thread_priority {
    SCENE_THREAD_PRIORITY_LOW = 1,
    SCENE_THREAD_PRIORITY_NORMAL,
    SCENE_THREAD_PRIORITY_HIGH
};

enum scene_idle_result {
    SCENE_IDLE_INVALID = 0,
    SCENE_IDLE_ACTIVE, /* work pending, skipped the hardware wait */
    SCENE_IDLE_WOKE    /* returned from an interruptible hardware wait */
};

struct scene_thread_info {
    scene_thread_id id;
    enum scene_thread_state state;
    enum scene_thread_priority priority;
    uintptr_t stack_bottom;
    uintptr_t stack_top; /* Exclusive; both bounds are zero for bootstrap. */
};

/* Submit from the BSP with preemption active. A set bit names an online
 * AP by its dense CPU index. The entry must be safe for parallel execution. */
struct scene_parallel_info {
    uint32_t affinity;
    uint32_t executed_on;
    uint32_t last_cpu; /* zero before first dispatch */
    uint64_t dispatches;
    uint64_t migrations;
    uint64_t timer_switches;
    uint64_t deferred_switches;
    uint64_t watchdog_ticks;
};

uint32_t scene_thread_parallel_cpus(void);
bool scene_thread_create_parallel(scene_thread_entry entry, void *context,
    enum scene_thread_priority priority, uint32_t affinity, scene_thread_id *id);
/* A parallel worker may narrow or expand its own mask. A change excluding
 * this CPU switches immediately. Invalid masks leave affinity unchanged. */
bool scene_thread_set_affinity(uint32_t affinity);
bool scene_thread_get_parallel_info(scene_thread_id id, struct scene_parallel_info *info);

/* BSP worker only. Run one slice per online CPU and join before return.
 * An unavailable AP's slice runs on the caller. Return actual participants
 * including the caller, or zero before starting if the call is invalid. */
size_t scene_thread_parallel_for(scene_cpu_job work, void *context);

/* BSP-only creation and collection. Init, create, yield,
 * wait, exit and reap require ordinary context with IF set. */
bool scene_thread_init(void);
/* The short form uses NORMAL. Publish the initial priority with the ID. */
bool scene_thread_create(scene_thread_entry entry, void *context, scene_thread_id *id);
bool scene_thread_create_with_priority(
    scene_thread_entry entry, void *context, enum scene_thread_priority priority,
    scene_thread_id *id
);
/* Run a kernel entry with the specified private user mappings. Pins the
 * space through reap. Regular create always uses the kernel root. */
bool scene_thread_create_in_space(
    scene_space_id space, scene_thread_entry entry, void *context,
    enum scene_thread_priority priority, scene_thread_id *id
);
/* Live workers only. No implicit switch, wakeup or queue reordering. */
bool scene_thread_set_priority(scene_thread_id id, enum scene_thread_priority priority);
/* Nestable scheduling exclusion on the calling CPU. Interrupts remain enabled in the region.
 * Balance on the same thread before yielding, blocking, returning or exiting. */
bool scene_thread_preempt_disable(void);
bool scene_thread_preempt_enable(void);
uint32_t scene_thread_preempt_depth(void);
/* Select a calibrated BSP local timer or return ownership to PIT. Bootstrap
 * only, with no workers and preemption stopped. */
bool scene_thread_use_local_timer(bool enable);
bool scene_thread_uses_local_timer(void);
/* Opt-in preemption for workers. Start/stop only from bootstrap with
 * no worker records. A zero quantum denotes inactive in a snapshot. */
struct scene_preemption_info {
    uint32_t quantum_ticks;
    uint64_t timer_switches;
    uint64_t deferred_switches;
    uint64_t user_exports;
    uint64_t user_returns;
    uint64_t user_ap_slices;
    uint64_t user_ap_migrations;
    uint32_t user_cpu_mask;
};
bool scene_thread_preemption_start(uint32_t quantum_ticks);
bool scene_thread_preemption_stop(void);
bool scene_thread_preemption_get_info(struct scene_preemption_info *info);
bool scene_thread_yield(void);
/* Bootstrap only. Service a bounded timer batch and yield to READY workers,
 * waiting first only if no work is currently runnable. */
enum scene_idle_result scene_thread_idle_once(void);
_Noreturn void scene_thread_exit(void);
bool scene_thread_reap(scene_thread_id id);
/* Any worker can sleep to a finite monotonic deadline. BSP join claims
 * one kernel worker and reaps it on success. Timeout and cancellation leave
 * it joinable. Process threads are owned by their process, never by join. */
enum scene_wait_result scene_thread_sleep_until(uint64_t deadline_ns);
enum scene_wait_result scene_thread_join_until(scene_thread_id id, uint64_t deadline_ns);
bool scene_thread_join(scene_thread_id id);
bool scene_thread_get_info(scene_thread_id id, struct scene_thread_info *info);
scene_thread_id scene_thread_current(void);
size_t scene_thread_count(void); /* Includes bootstrap and unreaped exits. */
size_t scene_thread_worker_capacity(void); /* Provisioned slots, zero before init. */

/* BSP and AP workers. Check and enqueue atomically against IRQs and peers.
 * recheck after a notification. Bootstrap drives yield or the idle loop. */
bool scene_thread_wait(
    struct scene_wait_queue *queue, scene_thread_condition condition, void *context
);
/* Check before blocking, even for deadline 0. An ordinary wake retries the
 * condition with the original deadline. Terminal wakes skip that retry. */
enum scene_wait_result scene_thread_wait_until(
    struct scene_wait_queue *queue, scene_thread_condition condition,
    void *context, uint64_t deadline_ns
);
/* Cancel the currently linked wait only. IRQ safe, never switches stacks. */
bool scene_thread_cancel_wait(scene_thread_id id);
/* Wakers may run in maskable IRQ context; they mark READY without switching. */
bool scene_wait_queue_wake_one(struct scene_wait_queue *queue);
size_t scene_wait_queue_wake_all(struct scene_wait_queue *queue);
size_t scene_wait_queue_pending(const struct scene_wait_queue *queue);

#endif
