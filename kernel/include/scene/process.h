#ifndef SCENE_PROCESS_H
#define SCENE_PROCESS_H

#include <scene/abi.h>
#include <scene/address_space.h>

typedef uint64_t scene_pid;
#define SCENE_KERNEL_PID UINT64_C(0)
#define SCENE_USER_STACK_TOP (SCENE_USER_LIMIT - UINT64_C(4096))
#define SCENE_USER_STACK_SIZE (64U * 1024U)

struct scene_image_start {
    uintptr_t entry;
    uintptr_t thread_pointer; /* Zero when no static TLS block is present. */
};

/* Synchronous trusted loader, no retained pointers or extra space pins.
 * Maps the image and optional TLS into a fresh space. The process owns the stack. */
typedef bool (*scene_image_loader)(
    scene_space_id space, const void *image, struct scene_image_start *start
);

/* Requires IF enabled and active worker preemption. PID zero represents
 * all kernel workers. Only the parent may consume a child's exit once. */
bool scene_process_spawn(scene_image_loader loader, const void *image, scene_pid *pid);
bool scene_process_spawn_args(scene_image_loader loader, const void *image,
    size_t argc, const char *const *argv, scene_pid *pid);
struct scene_streams {
    uint64_t input;
    uint64_t output;
};
enum scene_process_profile { SCENE_PROCESS_NATIVE, SCENE_PROCESS_RESPONDER, SCENE_PROCESS_LINKER };
bool scene_process_spawn_streams(scene_image_loader loader, const void *image,
    size_t argc, const char *const *argv, const struct scene_streams *streams,
    enum scene_process_profile profile, scene_pid *pid);
scene_pid scene_process_current(void);
scene_pid scene_process_parent(void);
size_t scene_process_count(void);
bool scene_process_try_wait(scene_pid pid, struct scene_exit_status *status);
bool scene_process_wait(scene_pid pid, struct scene_exit_status *status);
void scene_process_reap_orphans(void);
_Noreturn void scene_process_exit(int32_t code);

#endif
