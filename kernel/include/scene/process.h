#ifndef SCENE_PROCESS_H
#define SCENE_PROCESS_H

#include <scene/address_space.h>

typedef uint64_t scene_pid;
#define SCENE_KERNEL_PID UINT64_C(0)
#define SCENE_USER_STACK_TOP (SCENE_USER_LIMIT - UINT64_C(4096))
#define SCENE_USER_STACK_SIZE (64U * 1024U)

struct scene_exit_status {
    int32_t code;
    uint32_t fault; /* Zero for exit, otherwise vector + 1 (including #DE). */
    uint64_t error;
    uintptr_t address; /* CR2 for #PF, otherwise faulting instruction. */
};

/* Synchronous trusted loader, no retained pointers or extra space pins.
 * Maps the image into a fresh space. The process layer owns the stack. */
typedef bool (*scene_image_loader)(scene_space_id space, const void *image, uintptr_t *entry);

/* Requires IF enabled and active worker preemption. PID zero represents
 * all kernel workers. Only the parent may consume a child's exit once. */
bool scene_process_spawn(scene_image_loader loader, const void *image, scene_pid *pid);
scene_pid scene_process_current(void);
size_t scene_process_count(void);
bool scene_process_try_wait(scene_pid pid, struct scene_exit_status *status);
bool scene_process_wait(scene_pid pid, struct scene_exit_status *status);
void scene_process_reap_orphans(void);
_Noreturn void scene_process_exit(int32_t code);

#endif
