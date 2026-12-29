#include "request_internal.h"
#include "ipc_internal.h"
#include "thread_internal.h"

#include <scene/clock.h>
#include <scene/memory.h>

/* Each single-threaded client contributes at most one request. Its blocked
 * syscall owns the storage. Other processes use only tokens and copies
 * outside the condition lock. The sender unlinks before leaving its stack. */
struct pending {
    struct pending *next;
    struct scene_wait_queue done;
    scene_pid target;
    int64_t result;
    bool claimed;
    struct scene_request message;
};

static struct pending *requests;
static struct scene_wait_queue incoming;
static uint64_t next_token = 1;

/* Only bootstrap designates a service. Request permission never grants
 * asynchronous mailbox delivery or access to the underlying device. */
static scene_pid services[SCENE_SERVICE_DESKTOP + 1];

bool scene_service_publish(unsigned id, scene_pid pid) {
    if (!id || id >= SCENE_SERVICE_DESKTOP || !scene_thread_bootstrap()) {
        return false;
    }
    const uint64_t state = scene_condition_lock();
    scene_pid parent;
    const bool ok = !services[id] && scene_process_mailbox(pid, &parent) && !parent;
    if (ok) {
        services[id] = pid;
    }
    scene_condition_unlock(state);
    return ok;
}

/* Only the trusted display grant path can register init's desktop child. */
bool scene_service_desktop(scene_pid pid) {
    const scene_pid caller = scene_process_current();
    const uint64_t state = scene_condition_lock();
    scene_pid parent;
    const bool ok = !services[SCENE_SERVICE_DESKTOP] && scene_process_mailbox(pid, &parent) &&
        parent && parent == services[SCENE_SERVICE_INIT] && parent == caller;
    if (ok) {
        services[SCENE_SERVICE_DESKTOP] = pid;
    }
    scene_condition_unlock(state);
    return ok;
}

int64_t scene_service_lookup(uint64_t id) {
    if (!id || id >= sizeof(services) / sizeof(services[0])) {
        return -SCENE_EINVAL;
    }
    const uint64_t state = scene_condition_lock();
    const scene_pid pid = services[id];
    scene_condition_unlock(state);
    return pid ? (int64_t)pid : -SCENE_ENODEV;
}

static int64_t permitted(scene_pid sender, scene_pid target) {
    const int64_t error = scene_ipc_permitted(sender, target);
    if (target && services[SCENE_SERVICE_DESKTOP] == target && error != -SCENE_ESRCH) {
        return sender == services[SCENE_SERVICE_AUTOMATION] ? 0 : -SCENE_EACCES;
    }
    /* Discovery of init is for authenticating shutdown, not an IPC grant. */
    if (error == -SCENE_EACCES && (services[SCENE_SERVICE_NETWORK] == target ||
        services[SCENE_SERVICE_AUTOMATION] == target)) {
        return 0;
    }
    return error;
}

static int64_t wait_error(enum scene_wait_result result, uint64_t deadline) {
    if (result == SCENE_WAIT_TIMED_OUT) {
        return deadline ? -SCENE_ETIMEDOUT : -SCENE_EAGAIN;
    }
    return result == SCENE_WAIT_CANCELLED ? -SCENE_ECANCELED : -SCENE_EINVAL;
}

static void finish(struct pending *p, int64_t result) {
    p->result = result;
    (void)scene_wait_queue_wake_one(&p->done);
}

static bool active(struct pending *p) {
    if (p->result) {
        return false;
    }
    if (p->message.deadline != SCENE_WAIT_FOREVER &&
        scene_clock_monotonic_ns() >= p->message.deadline) {
        finish(p, -SCENE_ETIMEDOUT);
        return false;
    }
    return true;
}

void scene_request_recheck(void) {
    for (unsigned i = 1; i < sizeof(services) / sizeof(services[0]); ++i) {
        scene_pid parent;
        if (services[i] && !scene_process_mailbox(services[i], &parent)) {
            services[i] = 0;
        }
    }
    for (struct pending *p = requests; p; p = p->next) {
        if (!p->result) {
            const int64_t access = permitted(p->message.sender, p->target);
            if (access) {
                finish(p, access);
            }
        }
    }
}

/* A cycle of synchronous calls cannot make progress. Ignore completed
 * requests waiting for their owners to run and unlink them. */
static bool cycle(scene_pid sender, scene_pid target) {
    for (;;) {
        if (target == sender) {
            return true;
        }
        struct pending *p = requests;
        while (p && (p->message.sender != target || !active(p))) {
            p = p->next;
        }
        if (!p) {
            return false;
        }
        target = p->target;
    }
}

static bool completed(void *context) {
    return ((const struct pending *)context)->result != 0;
}

static int64_t request(scene_pid sender, scene_pid target, uintptr_t data, uint64_t deadline) {
    if (!target || sender == target) {
        return -SCENE_EINVAL;
    }
    struct pending p = {.target = target};
    const scene_space_id space = scene_space_current();
    /* Verify both directions before publishing a potentially mutating call.
     * Only the blocked caller can alter its private user mappings. */
    if (!scene_space_read(space, data, &p.message, sizeof(p.message)) ||
        !scene_space_write(space, data, &p.message, sizeof(p.message))) {
        return -SCENE_EFAULT;
    }
    if (p.message.reserved || !p.message.size || p.message.size > SCENE_REQUEST_MAX) {
        return -SCENE_EINVAL;
    }
    memset(p.message.bytes + p.message.size, 0, SCENE_REQUEST_MAX - p.message.size);
    p.message.sender = sender;
    p.message.deadline = deadline;
    const uint64_t state = scene_condition_lock();
    int64_t error = permitted(sender, target);
    if (!error) {
        if (!deadline || (deadline != SCENE_WAIT_FOREVER && scene_clock_monotonic_ns() >= deadline)) {
            error = deadline ? -SCENE_ETIMEDOUT : -SCENE_EAGAIN;
        } else if (cycle(sender, target)) {
            error = -SCENE_EDEADLK;
        } else if (!next_token || next_token > INT64_MAX) {
            error = -SCENE_ENOSPC;
        }
    }
    if (error) {
        scene_condition_unlock(state);
        return error;
    }
    p.message.token = next_token++;
    struct pending **slot = &requests;
    while (*slot) {
        slot = &(*slot)->next;
    }
    *slot = &p;
    (void)scene_wait_queue_wake_all(&incoming);
    scene_condition_unlock(state);

    const enum scene_wait_result result = scene_thread_wait_until(&p.done, completed, &p, deadline);
    const uint64_t saved = scene_condition_lock();
    slot = &requests;
    while (*slot != &p) {
        slot = &(*slot)->next;
    }
    *slot = p.next;
    scene_condition_unlock(saved);
    /* A peer can have published a reply just before the deadline, while
     * the timer was unlinking the expired wait. Honor a committed reply. */
    if (!p.result && result != SCENE_WAIT_SATISFIED) {
        return wait_error(result, deadline);
    }
    if (p.result > 0 && !scene_space_write(space, data, &p.message, sizeof(p.message))) {
        return -SCENE_EFAULT;
    }
    return p.result;
}

struct selection {
    scene_pid server;
    struct scene_request message;
};

static bool select_request(void *context) {
    struct selection *s = context;
    for (struct pending *p = requests; p; p = p->next) {
        if (p->target == s->server && !p->claimed && active(p)) {
            s->message = p->message;
            return true;
        }
    }
    return false;
}

static struct pending *lookup(scene_pid server, uint64_t token) {
    for (struct pending *p = requests; p; p = p->next) {
        if (p->target == server && p->message.token == token && active(p)) {
            return p;
        }
    }
    return 0;
}

static int64_t accept_request(scene_pid server, uintptr_t data, uint64_t deadline) {
    struct selection s = {.server = server};
    const enum scene_wait_result result =
        scene_thread_wait_until(&incoming, select_request, &s, deadline);
    if (result != SCENE_WAIT_SATISFIED) {
        return wait_error(result, deadline);
    }
    if (!scene_space_write(scene_space_current(), data, &s.message, sizeof(s.message))) {
        return -SCENE_EFAULT;
    }
    /* A client on another CPU may have timed out during the user copy. */
    const uint64_t state = scene_condition_lock();
    struct pending *p = lookup(server, s.message.token);
    const bool accepted = p && !p->claimed;
    if (accepted) {
        p->claimed = true;
    }
    scene_condition_unlock(state);
    return accepted ? (int64_t)s.message.size : -SCENE_ECANCELED;
}

static int64_t reply(scene_pid server, uint64_t token, uintptr_t data, size_t bytes) {
    uint8_t buffer[SCENE_REQUEST_MAX] = {0};
    if (!bytes || bytes > sizeof(buffer)) {
        return -SCENE_EINVAL;
    }
    if (!scene_space_read(scene_space_current(), data, buffer, bytes)) {
        return -SCENE_EFAULT;
    }
    const uint64_t state = scene_condition_lock();
    struct pending *p = lookup(server, token);
    const bool ok = p && p->claimed;
    if (ok) {
        p->message.size = (uint32_t)bytes;
        memcpy(p->message.bytes, buffer, sizeof(buffer));
        p->message.sender = server;
        finish(p, (int64_t)bytes);
    }
    scene_condition_unlock(state);
    return ok ? (int64_t)bytes : -SCENE_ESRCH;
}

int64_t scene_request_call(uint64_t op, uint64_t peer, uintptr_t data, uint64_t value) {
    const scene_pid self = scene_process_current();
    if (!self || !scene_thread_can_wait()) {
        return -SCENE_EINVAL;
    }
    if (op == SCENE_REQUEST_CALL) {
        return request(self, peer, data, value);
    }
    if (op == SCENE_REQUEST_NEXT && !peer) {
        return accept_request(self, data, value);
    }
    if (op == SCENE_REQUEST_REPLY) {
        return reply(self, peer, data, value);
    }
    if ((op == SCENE_REQUEST_PEER || op == SCENE_REQUEST_PARENT) && !data && !value) {
        const uint64_t state = scene_condition_lock();
        const struct pending *p = lookup(self, peer);
        scene_pid parent;
        const int64_t sender = p && p->claimed && scene_process_mailbox(p->message.sender, &parent)
            ? (int64_t)(op == SCENE_REQUEST_PARENT ? parent : p->message.sender) : -SCENE_ESRCH;
        scene_condition_unlock(state);
        return sender;
    }
    if (op == SCENE_REQUEST_ALIVE && peer && !data && !value) {
        const uint64_t state = scene_condition_lock();
        scene_pid parent;
        const int64_t alive = services[SCENE_SERVICE_AUTOMATION] == self
            ? (scene_process_mailbox(peer, &parent) ? 1 : 0) : -SCENE_EACCES;
        scene_condition_unlock(state);
        return alive;
    }
    return -SCENE_EINVAL;
}
