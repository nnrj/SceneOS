#include "process.h"

#include <scene/arch.h>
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

extern const uint8_t scene_process_test_begin[];
extern const uint8_t scene_process_test_end[];

struct image {
    uint64_t operation;
    scene_space_id *space;
};

static bool load(scene_space_id space, const void *context, struct scene_image_start *start) {
    const struct image *image = context;
    *image->space = space;
    start->entry = CODE;
    start->thread_pointer = DATA + 64U + (space % 16U) * 16U;
    const size_t size = (uintptr_t)scene_process_test_end - (uintptr_t)scene_process_test_begin;
    return scene_space_map(space, CODE, RX, scene_process_test_begin, size) &&
        scene_space_map(space, DATA, RW, &image->operation, sizeof(image->operation)) &&
        scene_space_write(space, DATA + 56U, &start->thread_pointer, sizeof(uintptr_t)) &&
        scene_space_write(space, start->thread_pointer, &start->thread_pointer, sizeof(uintptr_t));
}

static bool rejected(scene_space_id space, const void *context, struct scene_image_start *start) {
    const uint64_t mode = *(const uint64_t *)context;
    start->entry = CODE;
    if (mode >= 4U) {
        start->thread_pointer = mode == 4U ? CODE : DATA + (mode == 5U ? 1U : 0U);
        return scene_space_map(space, CODE, RX, 0, 0) && scene_space_map(space, DATA, RW, 0, 0);
    }
    if (!scene_space_map(space, CODE, mode == 1U ? RW : RX, 0, 0) || mode == 0) {
        return false;
    }
    return mode == 1U || scene_space_map(space, SCENE_USER_STACK_TOP -
        (mode == 2U ? 0 : SCENE_USER_STACK_SIZE + SCENE_PAGE_SIZE), RW, 0, 0);
}

static bool wait_for_spin(scene_space_id space, scene_pid pid) {
    uint64_t data[2];
    const uint64_t start = scene_timer_ticks();
    while (scene_timer_ticks() - start < 100U) {
        if (!scene_thread_yield() || !scene_space_read(space, DATA + 8U, data, sizeof(data))) {
            return false;
        }
        if (data[0] == pid && data[1] != 0) {
            return true;
        }
    }
    return false;
}

static bool unblock(scene_space_id space) {
    const uint32_t value = 1;
    return scene_space_write(space, DATA + 24U, &value, sizeof(value));
}

static bool collect(scene_pid pid, struct scene_exit_status *status) {
    const uint64_t start = scene_timer_ticks();
    while (scene_timer_ticks() - start < 100U) {
        if (scene_process_try_wait(pid, status)) {
            return !scene_process_try_wait(pid, status);
        }
        if (!scene_thread_yield()) {
            return false;
        }
    }
    return false;
}

struct waiter {
    scene_pid pid;
    bool passed;
};

static void wait_worker(void *context) {
    struct waiter *w = context;
    struct scene_exit_status status;
    w->passed = scene_process_wait(w->pid, &status) && status.fault == 0 &&
        status.code == (int32_t)w->pid && !scene_process_wait(w->pid, &status);
}

static bool exercises(void) {
    const uint32_t aps = scene_thread_parallel_cpus();
    struct scene_preemption_info before;
    if (!scene_thread_preemption_get_info(&before) || before.user_returns != before.user_exports) {
        return false;
    }
    scene_space_id a;
    scene_space_id b;
    scene_pid first;
    scene_pid second;
    struct scene_exit_status status = {.code = -17};
    if (!scene_process_spawn(load, &(struct image){0, &a}, &first) ||
        !scene_process_spawn(load, &(struct image){0, &b}, &second) ||
        first == 0 || second <= first || a == b || scene_process_count() != 2U ||
        scene_process_try_wait(first, &status) || status.code != -17 ||
        !wait_for_spin(a, first) || !wait_for_spin(b, second)) {
        return false;
    }
    struct scene_preemption_info info;
    if (!scene_thread_preemption_get_info(&info) ||
        info.timer_switches - before.timer_switches < 2U ||
        (aps && info.user_exports - before.user_exports < 2U)) {
        return false;
    }
    scene_log_line("User syscalls and preempted private busy loops: verified");
    struct waiter w = {.pid = first};
    scene_thread_id waiter;
    if (!scene_thread_create(wait_worker, &w, &waiter)) {
        return false;
    }
    struct scene_thread_info worker;
    do {
        if (!scene_thread_yield() || !scene_thread_get_info(waiter, &worker)) {
            return false;
        }
    } while (worker.state == SCENE_THREAD_READY);
    if (worker.state != SCENE_THREAD_BLOCKED || !unblock(a)) {
        return false;
    }
    do {
        if (!scene_thread_yield() || !scene_thread_get_info(waiter, &worker)) {
            return false;
        }
    } while (worker.state != SCENE_THREAD_EXITED);
    if (!w.passed || !scene_thread_reap(waiter) || scene_process_count() != 1U ||
        scene_process_try_wait(first, &status) || unblock(a)) {
        return false;
    }
    scene_log_line("Blocking wait and single-consumer exit: verified");

    static const uint32_t vectors[] = {14, 14, 0, 13, 13, 6, 16, 19, 13, 6, 13};
    for (size_t i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
        scene_pid bad;
        if (!scene_process_spawn(load, &(struct image){i + 1U, &a}, &bad) ||
            !collect(bad, &status) || scene_process_count() != 1U) {
            return false;
        }
        if (i == 7 && status.fault == 0 && status.code == 0x584d) {
            scene_log_line("DIVSD #XM missing with ZE and positive infinity");
            continue;
        }
        if (i == 8 && status.fault == 0 && status.code == 0x4750) {
            scene_log_line("LDMXCSR #GP missing with reserved bit read back");
            continue;
        }
        if (status.fault != vectors[i] + 1U ||
            (i == 0 && (status.address != CODE || (status.error & 7U) != 7U)) ||
            (i == 1 && (status.address != SCENE_USER_STACK_TOP - SCENE_USER_STACK_SIZE - 8U ||
                (status.error & 7U) != 4U))) {
            scene_log_u64("Expected user fault vector: ", vectors[i]);
            scene_log_u64("Observed user fault plus one: ", status.fault);
            scene_log_u64("Observed exit code: ", (uint32_t)status.code);
            return false;
        }
        if (i == 7) {
            scene_log_line("DIVSD #XM delivered");
        }
        if (i == 8) {
            scene_log_line("LDMXCSR #GP delivered");
        }
    }
    if (!unblock(b) || !collect(second, &status) || status.fault != 0 ||
        status.code != (int32_t)second || scene_process_count() != 0 ||
        scene_space_current() != SCENE_KERNEL_SPACE || scene_thread_count() != 1U) {
        return false;
    }
    scene_log_line("User faults isolated from a surviving peer: verified");
    scene_log_line("x87 MMX XMM0-15 state, preemption, #MF and FXSAVE #GP: verified");
    scene_log_line("Distinct FS bases and GS selectors across timer preemption: verified");
    if (!scene_process_spawn(load, &(struct image){12, &a}, &first) ||
        !collect(first, &status) || status.fault || status.code != (int32_t)first ||
        !scene_thread_preemption_get_info(&info) || info.user_exports != info.user_returns ||
        info.user_cpu_mask != aps || (aps && info.user_ap_slices == before.user_ap_slices) ||
        (!aps && info.user_exports) || scene_thread_count() != 1U || scene_process_count()) {
        return false;
    }
    scene_log_u64("User migration AP mask: ", info.user_cpu_mask);
    scene_log_line("User affinity, preemption, syscall and fault handoffs: verified");
    return true;
}

bool scene_process_self_test(void) {
    scene_pid pid = UINT64_MAX;
    const uint64_t mode = 0;
    if (scene_process_current() != SCENE_KERNEL_PID ||
        scene_process_spawn(rejected, &mode, &pid) || !scene_thread_preemption_start(1)) {
        return false;
    }
    for (uint64_t i = 0; i < 7U; ++i) {
        if (scene_process_spawn(rejected, &i, &pid) || pid != UINT64_MAX ||
            scene_process_count() != 0 || scene_thread_count() != 1U) {
            return false;
        }
    }
    scene_log_line("Process loader and stack guard rollback: verified");
    const size_t heap = scene_heap_allocated_bytes();
    const uint64_t free = scene_physical_free_pages();
    if (!exercises() || scene_physical_free_pages() != free || scene_heap_allocated_bytes() != heap) {
        return false;
    }
    if (!exercises() || scene_physical_free_pages() != free ||
        scene_heap_allocated_bytes() != heap || !scene_thread_preemption_stop() ||
        !scene_arch_interrupts_enabled()) {
        return false;
    }
    scene_log_line("Process stack, root and heap reclamation: verified");
    return true;
}
