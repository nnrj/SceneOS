#ifndef SCENE_CORE_THREAD_INTERNAL_H
#define SCENE_CORE_THREAD_INTERNAL_H

#include <scene/thread.h>

/* The process layer holds exclusive collection rights until parent wait
 * or orphan collection removes the process record. */
bool scene_thread_create_process(scene_space_id space, scene_thread_entry entry,
    void *context, scene_thread_id *id);
bool scene_thread_reap_process(scene_thread_id id);

/* Share the wait predicate lock with a short resource state transition.
 * Nesting is allowed. No allocation, user copies, scheduling or I/O inside. */
uint64_t scene_condition_lock(void);
void scene_condition_unlock(uint64_t state);
bool scene_thread_can_wait(void);
bool scene_thread_bootstrap(void);

/* Clock survey complete, IF enabled on the BSP. */
void scene_parallel_init(void);
/* Architecture idle and interrupt paths, always IF clear. */
bool scene_parallel_dispatch(size_t cpu);
void scene_parallel_tick(size_t cpu, bool job, bool local_timer);
void scene_parallel_collect(void);
void scene_parallel_watchdog(void);
void scene_thread_on_wait_ipi(void);
void scene_thread_on_wait_tick(void);

/* Architecture return path only. The tick handler has returned and EOI has
 * completed. Keep interrupts masked until the saved frame is restored. */
void scene_thread_on_timer_return(bool from_user);
uint32_t scene_thread_user_cpus(void);
/* Local thread queries and cross-CPU handoffs require IF clear. */
uint32_t scene_thread_user_affinity(void);
void scene_thread_user_service(void);
void scene_thread_user_return(void);
/* Ordinary BSP syscall context. */
bool scene_thread_user_set_affinity(uint64_t mask);
/* Finish publishing a process exit and switch atomically with IF clear. */
_Noreturn void scene_thread_exit_locked(void);

#endif
