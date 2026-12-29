#include <scene/arch.h>
#include <scene/block.h>
#include <scene/log.h>
#include <scene/thread.h>

#include "thread_internal.h"

enum operation { READ, WRITE, FLUSH };
struct request {
    struct request *next;
    const struct scene_block_device *device;
    enum operation op;
    uint64_t lba;
    size_t count;
    uint8_t *out;
    const uint8_t *in;
    struct scene_wait_queue completion;
    enum scene_block_result result;
    bool done;
};

/* SceneOS currently mounts one data controller. A request lives on the
 * caller's pinned stack. The queue never borrows a user pointer. */
static struct {
    const struct scene_block_device *device;
    scene_thread_id worker;
    struct request *head, *tail;
    struct scene_wait_queue ready;
    size_t outstanding;
    bool stopping;
#if defined(SCENEOS_BLOCK_SELF_TEST)
    struct request *current;
    uint32_t cpus;
    uint64_t submitted, completed;
#endif
} service;

static enum scene_block_result execute(struct request *r) {
    const struct scene_block_device *device = r->device;
    if (r->op == FLUSH) {
        const enum scene_block_result result = device->flush(device->context);
        if (result != SCENE_BLOCK_OK) {
            scene_log_u64("Block flush failed: ", result);
        }
        return result;
    }
    for (size_t i = 0; i < r->count; ++i) {
        const size_t offset = i * SCENE_BLOCK_SIZE;
        const enum scene_block_result result = r->op == WRITE ?
            device->write(device->context, r->lba + i, r->in + offset) :
            device->read(device->context, r->lba + i, r->out + offset);
        if (result != SCENE_BLOCK_OK) {
            scene_log_u64(r->op == WRITE ? "Block write failed at LBA: " :
                "Block read failed at LBA: ", r->lba + i);
            scene_log_u64("Block device error: ", result);
            return result;
        }
    }
    return SCENE_BLOCK_OK;
}

static bool take(void *context) {
    struct request **out = context;
    if (!service.head) {
        return service.stopping;
    }
    *out = service.head;
    service.head = service.head->next;
    if (!service.head) {
        service.tail = 0;
    }
#if defined(SCENEOS_BLOCK_SELF_TEST)
    service.current = *out;
#endif
    return true;
}

static void serve(void *context) {
    (void)context;
    for (;;) {
        struct request *r = 0;
        if (!scene_thread_wait(&service.ready, take, &r)) {
            continue;
        }
        if (!r) {
            return;
        }
        const enum scene_block_result result = execute(r);
        const uint64_t state = scene_condition_lock();
        r->result = result;
        r->done = true;
#if defined(SCENEOS_BLOCK_SELF_TEST)
        service.current = 0;
        ++service.completed;
#endif
        (void)scene_wait_queue_wake_one(&r->completion);
        scene_condition_unlock(state);
    }
}

static bool completed(void *context) {
    return ((const struct request *)context)->done;
}

static enum scene_block_result submit(struct request *r) {
    const bool worker = scene_thread_can_wait();
    const uint64_t state = scene_condition_lock();
    if (!service.device) {
        scene_condition_unlock(state);
        /* Before activation only BSP boot code can drive hardware directly. */
        if (!scene_thread_bootstrap() || !scene_thread_preempt_disable()) {
            return SCENE_BLOCK_INVALID;
        }
        const enum scene_block_result result = execute(r);
        (void)scene_thread_preempt_enable();
        return result;
    }
    if (!worker || service.device != r->device || service.stopping ||
        service.worker == scene_thread_current()) {
        scene_condition_unlock(state);
        return SCENE_BLOCK_INVALID;
    }
    if (service.tail) {
        service.tail->next = r;
    } else {
        service.head = r;
    }
    service.tail = r;
    ++service.outstanding;
#if defined(SCENEOS_BLOCK_SELF_TEST)
    ++service.submitted;
    service.cpus |= UINT32_C(1) << scene_cpu_current();
#endif
    (void)scene_wait_queue_wake_one(&service.ready);
    scene_condition_unlock(state);

    /* Cancellation cannot revoke a published buffer or abandon an accepted
     * journal write. Recheck completion even when a wait is cancelled. */
    while (!scene_thread_wait(&r->completion, completed, r)) {
    }
    const uint64_t flags = scene_condition_lock();
    --service.outstanding;
    scene_condition_unlock(flags);
    return r->result;
}

bool scene_block_active(void) {
    const uint64_t flags = scene_condition_lock();
    const bool active = service.device != 0;
    scene_condition_unlock(flags);
    return active;
}

bool scene_block_attached(const struct scene_block_device *device) {
    const uint64_t flags = scene_condition_lock();
    const bool attached = device && service.device == device;
    scene_condition_unlock(flags);
    return attached;
}

bool scene_block_start(const struct scene_block_device *device) {
    struct scene_preemption_info info;
    if (!device || !device->read || !device->blocks || !scene_thread_bootstrap() ||
        !scene_thread_preemption_get_info(&info) || !info.quantum_ticks ||
        scene_block_active() || !scene_thread_create_with_priority(serve, 0,
            SCENE_THREAD_PRIORITY_HIGH, &service.worker)) {
        return false;
    }
    const uint64_t state = scene_condition_lock();
    service.device = device;
#if defined(SCENEOS_BLOCK_SELF_TEST)
    service.cpus = 0;
    service.submitted = service.completed = 0;
#endif
    scene_condition_unlock(state);
    return true;
}

bool scene_block_stop(const struct scene_block_device *device) {
    if (!device || !scene_thread_bootstrap()) {
        return false;
    }
    const uint64_t flags = scene_condition_lock();
    if (service.device != device || service.stopping || service.outstanding) {
        scene_condition_unlock(flags);
        return false;
    }
    service.stopping = true;
    (void)scene_wait_queue_wake_one(&service.ready);
    scene_condition_unlock(flags);
    while (!scene_thread_reap(service.worker)) {
        if (!scene_thread_yield()) {
            scene_panic("Cannot retire block worker");
        }
    }
    const uint64_t saved = scene_condition_lock();
    service.worker = 0;
    service.device = 0;
    service.stopping = false;
    scene_condition_unlock(saved);
    return true;
}

#if defined(SCENEOS_BLOCK_SELF_TEST)
bool scene_test_block_pending(void) {
    const uint64_t flags = scene_condition_lock();
    const bool pending = service.current && service.current->op == WRITE;
    scene_condition_unlock(flags);
    return pending;
}

bool scene_test_block_balanced(uint32_t mask) {
    const uint64_t flags = scene_condition_lock();
    const bool ok = service.cpus == mask && service.completed &&
        service.completed == service.submitted && !service.current && !service.outstanding &&
        !service.head && !service.tail;
    scene_condition_unlock(flags);
    return ok;
}
#endif

static enum scene_block_result transfer(const struct scene_block_device *device,
    uint64_t lba, size_t count, uint8_t *out, const uint8_t *in) {
    if (device == 0 || device->read == 0 || (out == 0 && in == 0) ||
        count == 0 || count > SCENE_BLOCK_BATCH) {
        return SCENE_BLOCK_INVALID;
    }
    if (lba >= device->blocks || count > device->blocks - lba) {
        return SCENE_BLOCK_RANGE;
    }
    if (in != 0 && device->write == 0) {
        return SCENE_BLOCK_READ_ONLY;
    }
    struct request r = {
        .device = device, .op = in ? WRITE : READ, .lba = lba,
        .count = count, .out = out, .in = in
    };
    return submit(&r);
}

enum scene_block_result scene_block_read(const struct scene_block_device *device,
    uint64_t lba, size_t count, void *data) {
    return transfer(device, lba, count, data, 0);
}

enum scene_block_result scene_block_write(const struct scene_block_device *device,
    uint64_t lba, size_t count, const void *data) {
    return transfer(device, lba, count, 0, data);
}

enum scene_block_result scene_block_flush(const struct scene_block_device *device) {
    if (!device || !device->flush) {
        return SCENE_BLOCK_INVALID;
    }
    struct request r = {.device = device, .op = FLUSH};
    return submit(&r);
}
