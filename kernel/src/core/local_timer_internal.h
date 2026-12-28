#ifndef SCENE_CORE_LOCAL_TIMER_INTERNAL_H
#define SCENE_CORE_LOCAL_TIMER_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

/* All calls below run with IF clear. The architecture layer sends EOI
 * before forwarding an accepted periodic event to the scheduler. */
bool scene_local_timer_on_interrupt(void);
void scene_local_timer_after_eoi(void);
bool scene_local_timer_accept_pit(void);
bool scene_local_timer_claim(bool enable);
bool scene_local_timer_owned(void);
void scene_local_timer_begin_idle(uint64_t deadline_ns);
void scene_local_timer_end_idle(void);

#endif
