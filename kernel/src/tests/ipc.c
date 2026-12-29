#include "ipc.h"

#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/process.h>
#include <scene/thread.h>
#include <scene/timer.h>

#define CODE UINT64_C(0x400000)
#define DATA (CODE + SCENE_PAGE_SIZE)
#define RX (SCENE_PAGE_USER | SCENE_PAGE_EXECUTABLE)
#define RW (SCENE_PAGE_USER | SCENE_PAGE_WRITABLE)

extern const uint8_t scene_ipc_test_begin[];
extern const uint8_t scene_ipc_test_end[];
extern size_t scene_test_ipc_blocked_senders(void);
extern void scene_test_ipc_cpus(uint32_t *sent, uint32_t *received);

static bool load(scene_space_id space, const void *context, struct scene_image_start *start) {
    scene_space_id *const *output = context;
    **output = space;
    start->entry = CODE;
    const size_t size = (uintptr_t)scene_ipc_test_end - (uintptr_t)scene_ipc_test_begin;
    return scene_space_map(space, CODE, RX, scene_ipc_test_begin, size) &&
        scene_space_map(space, DATA, RW, 0, 0) &&
        scene_space_map(space, DATA + SCENE_PAGE_SIZE, RW, 0, 0);
}

static bool advance(scene_space_id space, uint64_t step) {
    return scene_space_write(space, DATA + 32U, &step, sizeof(step));
}

static bool wait_phase(scene_space_id space, uint64_t expected) {
    const uint64_t start = scene_timer_ticks();
    do {
        uint64_t phase;
        if (!scene_thread_yield() || !scene_space_read(space, DATA + 24U, &phase, sizeof(phase))) {
            return false;
        }
        if (phase == expected) {
            return true;
        }
    } while (scene_timer_ticks() - start < 100U);
    scene_log_u64("IPC phase timeout in space: ", space);
    scene_log_u64("IPC expected phase: ", expected);
    return false;
}

static bool collect(scene_pid pid) {
    struct scene_exit_status status;
    const uint64_t start = scene_timer_ticks();
    do {
        if (scene_process_try_wait(pid, &status)) {
            if (status.code || status.fault) {
                scene_log_u64("IPC unexpected exit PID: ", pid);
                scene_log_u64("IPC exit code: ", (uint32_t)status.code);
                scene_log_u64("IPC fault: ", status.fault);
            }
            return status.code == 0 && status.fault == 0;
        }
    } while (scene_thread_yield() && scene_timer_ticks() - start < 100U);
    scene_log_u64("IPC exit timeout PID: ", pid);
    return false;
}

static bool pair(uint64_t scenario, uint32_t source_cpu, uint32_t destination_cpu) {
    scene_log_u64("IPC scenario: ", scenario);
    scene_log_u64("IPC source CPU: ", source_cpu);
    scene_log_u64("IPC destination CPU: ", destination_cpu);
    scene_pid sender;
    scene_pid receiver;
    scene_space_id a;
    scene_space_id b;
    scene_space_id *out = &a;
    if (!scene_process_spawn(load, &out, &sender)) {
        return false;
    }
    out = &b;
    if (!scene_process_spawn(load, &out, &receiver)) {
        return false;
    }
    const uint64_t source[] = {receiver, 0, scenario, 0, 0, source_cpu};
    const uint64_t destination[] = {sender, 1, scenario, 0, 0, destination_cpu};
    /* Sample once both masks are installed. The first user instructions
     * before AFFINITY may themselves be preempted and migrated. */
    struct scene_preemption_info pinned;
    if (!scene_space_write(a, DATA, source, sizeof(source)) ||
        !scene_space_write(b, DATA, destination, sizeof(destination)) ||
        !wait_phase(a, 1) || !advance(b, 1) || !wait_phase(b, 1) ||
        !scene_thread_preemption_get_info(&pinned) || !advance(a, 1)) {
        return false;
    }
    const uint64_t start = scene_timer_ticks();
    while (scene_test_ipc_blocked_senders() != 1U) {
        if (!scene_thread_yield() || scene_timer_ticks() - start >= 100U) {
            scene_log_line("IPC sender did not block");
            return false;
        }
    }
    if (!advance(b, 2) || (scenario == 1 && (!wait_phase(a, 2) || !advance(b, 3)))) {
        return false;
    }
    struct scene_preemption_info after;
    /* Each pinned AP peer must stay there for all IPC, including waits. */
    const uint64_t transfers = (source_cpu ? 1U : 0U) + (destination_cpu ? 1U : 0U);
    if (!collect(receiver) || !collect(sender) || scene_test_ipc_blocked_senders() ||
        !scene_thread_preemption_get_info(&after)) {
        return false;
    }
    if (after.user_exports != pinned.user_exports ||
        after.user_returns - pinned.user_returns != transfers ||
        after.user_returns != after.user_exports) {
        scene_log_u64("IPC extra exports: ", after.user_exports - pinned.user_exports);
        scene_log_u64("IPC returns: ", after.user_returns - pinned.user_returns);
        return false;
    }
    return scene_process_count() == 0 && scene_thread_count() == 1U;
}

static bool contention(uint64_t scenario, uint32_t aps) {
    enum { SENDERS = 8 };
    scene_pid receiver, ids[SENDERS];
    scene_space_id sink, sources[SENDERS];
    scene_space_id *out = &sink;
    if (!scene_process_spawn(load, &out, &receiver)) {
        return false;
    }
    uint32_t mask = aps | 1U;
    for (unsigned i = 0; i < SENDERS; ++i) {
        out = &sources[i];
        if (!mask) {
            mask = aps | 1U;
        }
        const uint64_t cpu = (unsigned)__builtin_ctz(mask);
        mask &= mask - 1U;
        const uint64_t source[] = {receiver, 0, scenario, 0, 0, cpu};
        if (!scene_process_spawn(load, &out, &ids[i]) ||
            !scene_space_write(sources[i], DATA, source, sizeof(source))) {
            return false;
        }
    }
    const uint64_t cpu = aps ? (unsigned)__builtin_ctz(aps) : 0;
    const uint64_t target[] = {0, 1, scenario, 0, 0, cpu};
    if (!scene_space_write(sink, DATA, target, sizeof(target)) ||
        !scene_space_write(sink, DATA + 64U, ids, sizeof(ids)) || !wait_phase(sink, 1)) {
        return false;
    }
    for (unsigned i = 0; i < SENDERS; ++i) {
        if (!advance(sources[i], 1)) {
            return false;
        }
    }
    const uint64_t start = scene_timer_ticks();
    while (scene_test_ipc_blocked_senders() != SENDERS) {
        if (!scene_thread_yield() || scene_timer_ticks() - start >= 200U) {
            scene_log_u64("IPC stalled writers: ", scene_test_ipc_blocked_senders());
            return false;
        }
    }
    if (!advance(sink, 1) || !collect(receiver)) {
        return false;
    }
    for (unsigned i = 0; i < SENDERS; ++i) {
        if (!collect(ids[i])) {
            return false;
        }
    }
    return !scene_test_ipc_blocked_senders() && !scene_process_count() &&
        scene_thread_count() == 1U && scene_thread_worker_capacity() == SCENE_THREAD_INITIAL_CAPACITY;
}

bool scene_ipc_self_test(void) {
    const size_t heap = scene_heap_allocated_bytes();
    const uint64_t free = scene_physical_free_pages();
    const uint32_t aps = scene_thread_parallel_cpus();
    const uint32_t a = aps ? (uint32_t)__builtin_ctz(aps) : 0;
    const uint32_t other = aps & (aps - 1U);
    const uint32_t b = other ? (uint32_t)__builtin_ctz(other) : 0;
    if (!scene_thread_preemption_start(1) || !pair(0, 0, a)) {
        return false;
    }
    scene_log_line("Mailbox blocking, FIFO wrap and checked user buffers: verified");
    if (scene_physical_free_pages() != free || !pair(1, a, b) || !pair(2, a, b)) {
        return false;
    }
    scene_log_line("Mailbox deadline, permission revocation and peer exit: verified");
    if (!pair(0, a, a)) {
        return false;
    }
    for (uint32_t mask = other; mask; mask &= mask - 1U) {
        if (!pair(0, a, (uint32_t)__builtin_ctz(mask))) {
            return false;
        }
    }
    uint32_t sent;
    uint32_t received;
    scene_test_ipc_cpus(&sent, &received);
    if (sent != (aps | 1U) || received != sent) {
        scene_log_u64("IPC send mask: ", sent);
        scene_log_u64("IPC receive mask: ", received);
        return false;
    }
    scene_log_u64("Mailbox direct send and receive CPU mask: ", sent);
    if (!contention(3, aps) || scene_physical_free_pages() != free ||
        scene_heap_allocated_bytes() != heap || !contention(4, aps)) {
        return false;
    }
    scene_log_line("Mailbox eight blocked senders, ordered drain and receiver teardown: verified");
    return scene_thread_preemption_stop() &&
        scene_physical_free_pages() == free && scene_heap_allocated_bytes() == heap;
}
