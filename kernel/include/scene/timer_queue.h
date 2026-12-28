#ifndef SCENE_TIMER_QUEUE_H
#define SCENE_TIMER_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SCENE_TIMER_INITIAL_CAPACITY 32U
#define SCENE_TIMER_DISPATCH_BUDGET 32U
/* Historical name for the boot reserve, not a runtime limit. */
#define SCENE_TIMER_QUEUE_CAPACITY SCENE_TIMER_INITIAL_CAPACITY

typedef uint64_t scene_timer_id;
typedef void (*scene_timer_callback)(void *context);

/* Initialize once at boot. Scheduling with IF clear uses existing space
 * only. IDs are opaque. Failure leaves the output ID unchanged. */
void scene_timer_queue_init(void);
bool scene_timer_schedule_at(
    uint64_t deadline_ns,
    scene_timer_callback callback,
    void *context,
    scene_timer_id *timer_id
);
bool scene_timer_schedule_after(
    uint64_t delay_ns,
    scene_timer_callback callback,
    void *context,
    scene_timer_id *timer_id
);
bool scene_timer_cancel(scene_timer_id timer_id);
/* BSP-serialized. due() is a non-dispatching snapshot. A limit of zero
 * dispatches nothing, and newly armed callbacks count against the limit.
 * Dispatch requires ordinary context with IF set. */
bool scene_timer_due(void);
/* Copy the earliest deadline. Empty queues leave the output unchanged. */
bool scene_timer_next_deadline(uint64_t *deadline_ns);
size_t scene_timer_run_due_limit(size_t limit);
size_t scene_timer_run_due(void);
size_t scene_timer_pending(void);
size_t scene_timer_capacity(void);

#endif
