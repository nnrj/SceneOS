#ifndef SCENE_CORE_THREAD_INTERNAL_H
#define SCENE_CORE_THREAD_INTERNAL_H

/* Architecture return path only. The tick handler has returned and EOI has
 * completed. Keep interrupts masked until the saved frame is restored. */
void scene_thread_on_timer_return(void);
/* Finish publishing a process exit and switch atomically with IF clear. */
_Noreturn void scene_thread_exit_locked(void);

#endif
