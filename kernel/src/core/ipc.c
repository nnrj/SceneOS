#include "ipc_internal.h"
#include "request_internal.h"
#include "thread_internal.h"

#if defined(SCENEOS_IPC_SELF_TEST)
#include <scene/cpu.h>
#endif

_Static_assert(sizeof(struct scene_message) == 144U, "Unexpected user message layout");

/* Outlives every target. Sleeping senders retain only a PID and a private copy
 * on their own kernel stack. The condition lock covers process lookup,
 * grants, queue indices and publication, including notifications. */
static struct scene_wait_queue writable;

#if defined(SCENEOS_IPC_SELF_TEST)
static uint32_t send_cpus, receive_cpus;

void scene_test_ipc_cpus(uint32_t *sent, uint32_t *received) {
    const uint64_t state = scene_condition_lock();
    *sent = send_cpus;
    *received = receive_cpus;
    scene_condition_unlock(state);
}

size_t scene_test_ipc_blocked_senders(void) {
    return scene_wait_queue_pending(&writable);
}
#endif

void scene_mailbox_init(struct scene_mailbox *box) {
    box->readable = (struct scene_wait_queue){0};
    box->head = 0;
    box->count = 0;
    for (size_t i = 0; i < SCENE_SENDER_LIMIT; ++i) {
        box->allowed[i] = 0;
    }
}

static scene_pid *grant(struct scene_mailbox *box, scene_pid sender) {
    for (size_t i = 0; i < SCENE_SENDER_LIMIT; ++i) {
        if (box->allowed[i] == sender) {
            return &box->allowed[i];
        }
    }
    return 0;
}

void scene_mailbox_forget(struct scene_mailbox *box, scene_pid sender) {
    scene_pid *slot = grant(box, sender);
    if (slot != 0) {
        *slot = 0;
    }
}

void scene_ipc_notify_exit(void) {
    scene_request_recheck();
    (void)scene_wait_queue_wake_all(&writable);
}

int64_t scene_ipc_allow(scene_pid sender, uint64_t enable) {
    const scene_pid receiver = scene_process_current();
    if (sender == 0 || receiver == sender || enable > 1U) {
        return -SCENE_EINVAL;
    }
    const uint64_t state = scene_condition_lock();
    scene_pid parent;
    struct scene_mailbox *box = scene_process_mailbox(receiver, &parent);
    int64_t result = 0;
    if (box == 0 || scene_process_mailbox(sender, &parent) == 0) {
        result = -SCENE_ESRCH;
    } else if (enable == 0) {
        scene_mailbox_forget(box, sender);
        scene_request_recheck();
        (void)scene_wait_queue_wake_all(&writable);
    } else if (grant(box, sender) == 0) {
        scene_pid *slot = grant(box, 0);
        if (slot == 0) {
            result = -SCENE_ENOSPC;
        } else {
            *slot = sender;
        }
    }
    scene_condition_unlock(state);
    return result;
}

struct pending_send {
    scene_pid sender;
    scene_pid target;
    size_t size;
    uint8_t bytes[SCENE_MESSAGE_MAX];
    int64_t result;
};

static int64_t allowed(scene_pid sender, scene_pid target, struct scene_mailbox **box) {
    scene_pid parent, peer_parent;
    *box = scene_process_mailbox(target, &peer_parent);
    if (!*box || !scene_process_mailbox(sender, &parent)) {
        return -SCENE_ESRCH;
    }
    return peer_parent == sender || parent == target || grant(*box, sender) ? 0 : -SCENE_EACCES;
}

int64_t scene_ipc_permitted(scene_pid sender, scene_pid receiver) {
    struct scene_mailbox *box;
    return allowed(sender, receiver, &box);
}

static bool enqueue(void *context) {
    struct pending_send *send = context;
    struct scene_mailbox *box;
    send->result = allowed(send->sender, send->target, &box);
    if (send->result) {
        return true;
    }
    if (box->count == SCENE_MAILBOX_DEPTH) {
        return false;
    } else {
        struct scene_message *message =
            &box->messages[(box->head + box->count) % SCENE_MAILBOX_DEPTH];
        message->sender = send->sender;
        message->size = send->size;
        for (size_t i = 0; i < SCENE_MESSAGE_MAX; ++i) {
            message->bytes[i] = i < send->size ? send->bytes[i] : 0;
        }
        ++box->count;
#if defined(SCENEOS_IPC_SELF_TEST)
        send_cpus |= UINT32_C(1) << scene_cpu_current();
#endif
        (void)scene_wait_queue_wake_one(&box->readable);
        send->result = (int64_t)send->size;
    }
    return true;
}

static int64_t wait_error(enum scene_wait_result result, uint64_t deadline) {
    if (result == SCENE_WAIT_TIMED_OUT) {
        return deadline == 0 ? -SCENE_EAGAIN : -SCENE_ETIMEDOUT;
    }
    return result == SCENE_WAIT_CANCELLED ? -SCENE_ECANCELED : -SCENE_EINVAL;
}

int64_t scene_ipc_send(scene_pid target, uintptr_t address, size_t size, uint64_t deadline) {
    struct pending_send send;
    send.sender = scene_process_current();
    send.target = target;
    send.size = size;
    if (target == 0 || target == send.sender || size == 0) {
        return -SCENE_EINVAL;
    }
    if (size > SCENE_MESSAGE_MAX) {
        return -SCENE_EMSGSIZE;
    }
    if (!scene_space_read(scene_space_current(), address, send.bytes, size)) {
        return -SCENE_EFAULT;
    }
    const enum scene_wait_result result =
        scene_thread_wait_until(&writable, enqueue, &send, deadline);
    return result == SCENE_WAIT_SATISFIED ? send.result : wait_error(result, deadline);
}

static bool readable(void *context) {
    const struct scene_mailbox *box = context;
    return box->count != 0;
}

int64_t scene_ipc_receive(uintptr_t address, uint64_t deadline) {
    /* One user thread owns the receiving end through return. Producers only
     * append, so a failed copy can leave the head untouched for a retry. */
    const uint64_t state = scene_condition_lock();
    scene_pid parent;
    struct scene_mailbox *box = scene_process_mailbox(scene_process_current(), &parent);
    scene_condition_unlock(state);
    if (box == 0) {
        return -SCENE_ESRCH;
    }
    const enum scene_wait_result result =
        scene_thread_wait_until(&box->readable, readable, box, deadline);
    if (result != SCENE_WAIT_SATISFIED) {
        return wait_error(result, deadline);
    }
    const struct scene_message *message = &box->messages[box->head];
    const int64_t size = (int64_t)message->size;
    if (!scene_space_write(scene_space_current(), address, message, sizeof(*message))) {
        return -SCENE_EFAULT;
    }
    const uint64_t saved = scene_condition_lock();
    box->head = (box->head + 1U) % SCENE_MAILBOX_DEPTH;
    --box->count;
#if defined(SCENEOS_IPC_SELF_TEST)
    receive_cpus |= UINT32_C(1) << scene_cpu_current();
#endif
    (void)scene_wait_queue_wake_all(&writable);
    scene_condition_unlock(saved);
    return size;
}
