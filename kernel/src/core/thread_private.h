#ifndef SCENE_THREAD_PRIVATE_H
#define SCENE_THREAD_PRIVATE_H

#include <scene/arch.h>
#include <scene/thread.h>

enum wake_reason {
    WAKE_RECHECK,
    WAKE_TIMEOUT,
    WAKE_CANCEL
};

struct thread {
    struct scene_arch_context continuation;
    struct scene_space *space;
    struct scene_thread_info info;
    scene_thread_entry entry;
    void *context;
    uint64_t initial_interrupt_state;
    uint32_t preempt_depth;
    uint32_t ticks_left;
    struct scene_wait_queue *wait_queue;
    size_t slot;
    size_t wait_previous;
    size_t wait_next;
    uint64_t deadline_ns;
    enum wake_reason wake_reason;
    struct scene_wait_queue join_waiters;
    size_t joining;
    bool claimed;
    uint32_t user_mask;
    bool process_owned;
    bool parallel;
};

/* Stable worker addresses. The BSP alone owns slot allocation, ID, join
 * claims and reclamation. APs publish completion by slot. */
void scene_parallel_publish(size_t slot, struct thread *thread, uint32_t mask, uint32_t quantum);
bool scene_parallel_priority(size_t slot, enum scene_thread_priority priority);
enum scene_thread_state scene_parallel_state(size_t slot);
void scene_parallel_remove(size_t slot);
bool scene_parallel_info(size_t slot, struct scene_parallel_info *info);
struct thread *scene_parallel_current(size_t cpu);
void scene_parallel_complete(size_t slot);
void scene_parallel_suspend(bool exiting);
void scene_parallel_service(void);
void scene_parallel_block(void);
void scene_parallel_wake(size_t slot);
void scene_parallel_defer_end(void);
void scene_parallel_start(void);

#endif
