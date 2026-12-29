#ifndef SCENE_IPC_INTERNAL_H
#define SCENE_IPC_INTERNAL_H

#include <scene/abi.h>
#include <scene/process.h>
#include <scene/thread.h>

#define SCENE_MAILBOX_DEPTH 8U
#define SCENE_SENDER_LIMIT 8U

struct scene_mailbox {
    struct scene_wait_queue readable;
    size_t head;
    size_t count;
    scene_pid allowed[SCENE_SENDER_LIMIT];
    struct scene_message messages[SCENE_MAILBOX_DEPTH];
};

/* Borrow under the wait predicate lock. Only a live single-threaded receiver
 * may keep its own box after unlock. Null for a missing or exited peer. */
struct scene_mailbox *scene_process_mailbox(scene_pid pid, scene_pid *parent);
void scene_mailbox_init(struct scene_mailbox *box);
void scene_mailbox_forget(struct scene_mailbox *box, scene_pid sender);
/* Hold the condition lock. Check liveness and existing sender permissions. */
int64_t scene_ipc_permitted(scene_pid sender, scene_pid receiver);
void scene_ipc_notify_exit(void);
int64_t scene_ipc_send(scene_pid target, uintptr_t address, size_t size, uint64_t deadline);
int64_t scene_ipc_receive(uintptr_t address, uint64_t deadline);
int64_t scene_ipc_allow(scene_pid sender, uint64_t enable);

#endif
