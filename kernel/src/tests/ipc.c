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
    return false;
}

static bool collect(scene_pid pid) {
    struct scene_exit_status status;
    const uint64_t start = scene_timer_ticks();
    do {
        if (scene_process_try_wait(pid, &status)) {
            return status.code == 0 && status.fault == 0;
        }
    } while (scene_thread_yield() && scene_timer_ticks() - start < 100U);
    return false;
}

static bool pair(uint64_t scenario) {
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
    const uint64_t source[] = {receiver, 0, scenario};
    const uint64_t destination[] = {sender, 1, scenario};
    if (!scene_space_write(a, DATA, source, sizeof(source)) ||
        !scene_space_write(b, DATA, destination, sizeof(destination)) ||
        !wait_phase(a, 1) || !advance(b, 1) || !wait_phase(b, 1) || !advance(a, 1)) {
        return false;
    }
    const uint64_t start = scene_timer_ticks();
    while (scene_test_ipc_blocked_senders() != 1U) {
        if (!scene_thread_yield() || scene_timer_ticks() - start >= 100U) {
            return false;
        }
    }
    if (!advance(b, 2) || (scenario == 1 && (!wait_phase(a, 2) || !advance(b, 3)))) {
        return false;
    }
    return collect(receiver) && collect(sender) && scene_test_ipc_blocked_senders() == 0 &&
        scene_process_count() == 0 && scene_thread_count() == 1U;
}

bool scene_ipc_self_test(void) {
    const size_t heap = scene_heap_allocated_bytes();
    const uint64_t free = scene_physical_free_pages();
    if (!scene_thread_preemption_start(1) || !pair(0)) {
        return false;
    }
    scene_log_line("Mailbox blocking, FIFO wrap and checked user buffers: verified");
    if (scene_physical_free_pages() != free || !pair(1) || !pair(2)) {
        return false;
    }
    scene_log_line("Mailbox deadline, permission revocation and peer exit: verified");
    return pair(0) && scene_thread_preemption_stop() &&
        scene_physical_free_pages() == free && scene_heap_allocated_bytes() == heap;
}
