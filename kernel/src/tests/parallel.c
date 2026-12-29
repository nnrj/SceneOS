#include "smp.h"

#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/descriptors.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/thread.h>

#define TIMEOUT UINT64_C(3000000000)
#define BIT(n) (UINT32_C(1) << (n))
#define FIRST_AP BIT(1)
#define COUNT (SCENE_THREAD_INITIAL_CAPACITY + 4U)

extern bool scene_test_thread_registers(uint64_t seed);
extern bool scene_test_parallel_fx(uint64_t seed, uint32_t mask);

struct probe {
    scene_thread_id id;
    uintptr_t top;
    uintptr_t stack;
    bool valid;
    uint32_t step;
};

static struct probe probes[COUNT];
static bool started, ready, finish;
static uint32_t first_cpus;
static uint32_t visited;
static uint32_t jobs;
static uint32_t rendezvous;

static bool wait_flag(bool *flag) {
    const uint64_t end = scene_clock_monotonic_ns() + TIMEOUT;
    while (!__atomic_load_n(flag, __ATOMIC_ACQUIRE)) {
        if (scene_clock_monotonic_ns() > end) {
            return false;
        }
        scene_arch_cpu_relax();
    }
    return true;
}

static bool await_state(scene_thread_id id, enum scene_thread_state expected) {
    const uint64_t end = scene_clock_monotonic_ns() + TIMEOUT;
    struct scene_thread_info info;
    while (scene_thread_get_info(id, &info)) {
        if (info.state == expected) {
            return true;
        }
        if (scene_clock_monotonic_ns() > end || !scene_thread_yield()) {
            break;
        }
    }
    return false;
}

static bool await_exit(scene_thread_id id) {
    return await_state(id, SCENE_THREAD_EXITED);
}

static void spin(void *context) {
    struct probe *p = context;
    p->top = scene_arch_kernel_stack_top();
    p->stack = (uintptr_t)&p;
    const uint64_t id = scene_thread_current();
    __atomic_store_n(&started, true, __ATOMIC_RELEASE);
    /* The other worker cannot run on this AP without preemption. */
    p->valid = wait_flag(&ready) && id == p->id && scene_thread_current() == id &&
        scene_cpu_current() == 1 && wait_flag(&finish);
}

static void deferred(void *context) {
    struct probe *p = context;
    scene_thread_id invalid;
    if (scene_cpu_current() != 1 || !scene_thread_preempt_disable() ||
        !scene_thread_preempt_disable() || scene_thread_preempt_depth() != 2U ||
        scene_thread_yield() || scene_thread_set_affinity(FIRST_AP) ||
        scene_thread_create(spin, 0, &invalid) || scene_thread_join(p->id) ||
        scene_thread_idle_once() != SCENE_IDLE_INVALID ||
        scene_thread_sleep_until(0) != SCENE_WAIT_INVALID) {
        scene_panic("AP scheduling exclusions failed");
    }
    const uint64_t end = scene_clock_monotonic_ns() + UINT64_C(65000000);
    while (scene_clock_monotonic_ns() < end) {
        scene_arch_cpu_relax();
    }
    __atomic_store_n(&ready, true, __ATOMIC_RELEASE);
    p->valid = scene_thread_preempt_enable() && scene_thread_preempt_depth() == 1U &&
        scene_thread_preempt_enable() && scene_thread_preempt_depth() == 0 &&
        scene_thread_current() == p->id && scene_arch_interrupts_enabled();
}

static void check_job(size_t cpu, void *context) {
    if (context == probes && (!cpu || (!scene_thread_current() && !scene_thread_yield()))) {
        (void)__atomic_fetch_or(&jobs, BIT(cpu), __ATOMIC_RELAXED);
    }
}

static bool check_preemption(uint32_t mask) {
    scene_thread_id a, b;
    struct scene_parallel_info info;
    struct scene_thread_info t;
    if (scene_thread_set_affinity(mask) ||
        scene_thread_create_parallel(spin, 0, SCENE_THREAD_PRIORITY_NORMAL, 0, &a) ||
        scene_thread_create_parallel(spin, 0, SCENE_THREAD_PRIORITY_NORMAL, mask | 1U, &a) ||
        scene_thread_create_parallel(spin, 0, SCENE_THREAD_PRIORITY_NORMAL, BIT(9), &a) ||
        !scene_thread_create_parallel(spin, &probes[0], SCENE_THREAD_PRIORITY_NORMAL,
            FIRST_AP, &probes[0].id) || !wait_flag(&started)) {
        return false;
    }
    a = probes[0].id;
    if (!scene_thread_get_info(a, &t) || t.stack_top != probes[0].top ||
        probes[0].stack < t.stack_bottom || probes[0].stack >= t.stack_top ||
        scene_thread_reap(a) || scene_thread_preemption_stop() ||
        !scene_thread_set_priority(a, SCENE_THREAD_PRIORITY_LOW) ||
        !scene_thread_create_parallel(deferred, &probes[1], SCENE_THREAD_PRIORITY_HIGH,
            FIRST_AP, &probes[1].id) || !wait_flag(&ready)) {
        return false;
    }
    b = probes[1].id;
    if (!await_exit(b) || !probes[1].valid || !scene_thread_get_parallel_info(b, &info) ||
        !info.deferred_switches || !scene_thread_reap(b) ||
        scene_thread_get_parallel_info(b, &info) || !scene_cpu_run_all(check_job, probes) ||
        jobs != (mask | 1U)) {
        return false;
    }
    __atomic_store_n(&finish, true, __ATOMIC_RELEASE);
    return await_exit(a) && probes[0].valid && scene_thread_get_parallel_info(a, &info) &&
        info.timer_switches && info.last_cpu == 1 && info.dispatches >= 2 && !info.migrations &&
        scene_thread_reap(a) && !scene_thread_get_info(a, &t);
}

static void lose_timer(void *context) {
    (void)context;
    const uint64_t flags = scene_arch_interrupts_save();
    scene_arch_local_timer_stop();
    scene_arch_interrupts_restore(flags);
    /* This thread cannot yield. Force a PIT check to recover the AP timer. */
    const uint64_t end = scene_clock_monotonic_ns() + UINT64_C(180000000);
    while (scene_clock_monotonic_ns() < end) {
        scene_arch_cpu_relax();
    }
}

static bool check_watchdog(void) {
    scene_thread_id id;
    struct scene_parallel_info info;
    return scene_thread_create_parallel(lose_timer, 0, SCENE_THREAD_PRIORITY_HIGH, FIRST_AP, &id) &&
        await_exit(id) && scene_thread_get_parallel_info(id, &info) &&
        info.watchdog_ticks && info.timer_switches > info.watchdog_ticks && scene_thread_reap(id);
}

static void parallel_work(void *context) {
    struct probe *p = context;
    const uint64_t id = scene_thread_current();
    const uint32_t mask = scene_thread_parallel_cpus();
    const uint64_t end = scene_clock_monotonic_ns() + TIMEOUT;
    p->step = 1;
    (void)__atomic_fetch_or(&first_cpus, BIT(scene_cpu_current()), __ATOMIC_RELAXED);
    (void)__atomic_fetch_add(&rendezvous, 1U, __ATOMIC_RELEASE);
    /* All unpinned workers stay runnable until every AP has executed
     * some work. Admission time alone cannot measure load distribution. */
    for (;;) {
        (void)__atomic_fetch_or(&visited, BIT(scene_cpu_current()), __ATOMIC_RELEASE);
        if (__atomic_load_n(&rendezvous, __ATOMIC_ACQUIRE) == COUNT &&
            __atomic_load_n(&visited, __ATOMIC_ACQUIRE) == mask) {
            break;
        }
        if (scene_clock_monotonic_ns() > end || !scene_thread_yield()) {
            return;
        }
    }
    p->step = 2;
    if (id != p->id || scene_thread_set_affinity(1) || scene_thread_set_affinity(0) ||
        !scene_test_thread_registers(id)) {
        return;
    }
    const uintptr_t top = scene_arch_kernel_stack_top();
    const uintptr_t local = (uintptr_t)&p;
    p->step = 3;
    if (local >= top || top - local > SCENE_THREAD_STACK_SIZE) {
        return;
    }
    for (size_t i = 0; i < 32U; ++i) {
        if (!scene_thread_yield() || !scene_arch_interrupts_enabled() ||
            scene_arch_kernel_stack_top() != top || !scene_arch_interrupts_enabled()) {
            return;
        }
    }
    for (size_t cpu = 1; cpu < scene_cpu_count(); ++cpu) {
        p->step = (uint32_t)cpu * 10U;
        /* Move a suspended worker, including its SIMD state, to every AP. */
        if (!scene_test_parallel_fx(id * 31U + cpu, BIT(cpu))) {
            return;
        }
        ++p->step;
        if (scene_cpu_current() != cpu) {
            return;
        }
        ++p->step;
        if (scene_arch_kernel_stack_top() != top) {
            return;
        }
        ++p->step;
        if (scene_thread_current() != id) {
            return;
        }
        ++p->step;
        uint8_t *bytes = scene_heap_allocate(5100, 16);
        if (!bytes) {
            return;
        }
        ++p->step;
        bytes[0] = (uint8_t)id;
        bytes[5099] = (uint8_t)cpu;
        if (!scene_thread_yield() || bytes[0] != (uint8_t)id || bytes[5099] != (uint8_t)cpu ||
            !scene_heap_free(bytes)) {
            return;
        }
    }
    p->step = 100;
    p->valid = scene_thread_set_affinity(mask) && scene_arch_interrupts_enabled();
}

static bool check_balance(uint32_t mask) {
    for (size_t i = 0; i < COUNT; ++i) {
        probes[i] = (struct probe){0};
        if (!scene_thread_create_parallel(parallel_work, &probes[i],
                SCENE_THREAD_PRIORITY_NORMAL, mask, &probes[i].id)) {
            return false;
        }
    }
    if (scene_thread_count() != COUNT + 1U || scene_thread_worker_capacity() < COUNT) {
        return false;
    }
    for (size_t i = COUNT; i > 0; --i) {
        const struct probe *p = &probes[i - 1U];
        struct scene_parallel_info info = {0};
        const bool exited = await_exit(p->id);
        const bool valid = scene_thread_get_parallel_info(p->id, &info);
        if (!exited || !valid || !p->valid ||
            info.migrations < scene_cpu_count() - 2U || info.dispatches < 97 ||
            info.affinity != mask || !scene_thread_reap(p->id)) {
            scene_log_u64("Parallel worker ID: ", p->id);
            scene_log_u64("Last verified stage: ", exited ? p->step : 0);
            scene_log_u64("Worker migrations: ", info.migrations);
            scene_log_u64("Worker dispatches: ", info.dispatches);
            scene_log_u64("Unpinned CPU coverage: ", __atomic_load_n(&visited, __ATOMIC_ACQUIRE));
            return false;
        }
    }
    scene_log_u64("First dispatch CPU mask: ", first_cpus);
    scene_log_u64("Unpinned CPU coverage: ", visited);
    return visited == mask && scene_thread_worker_capacity() == SCENE_THREAD_INITIAL_CAPACITY;
}

static void joiner(void *context) {
    struct probe *p = context;
    p->valid = scene_thread_join_until(p->id, 0) == SCENE_WAIT_TIMED_OUT &&
        scene_thread_join_until(p->id, scene_clock_monotonic_ns() + TIMEOUT) == SCENE_WAIT_SATISFIED;
}

static void joined(void *context) {
    (void)context;
    if (!wait_flag(&finish)) {
        scene_panic("Missing BSP join");
    }
}

static bool check_join(void) {
    scene_thread_id id;
    struct scene_thread_info info;
    struct probe p = {0};
    __atomic_store_n(&finish, false, __ATOMIC_RELEASE);
    if (!scene_thread_create_parallel(joined, 0, SCENE_THREAD_PRIORITY_NORMAL,
            scene_thread_parallel_cpus(), &p.id) || !scene_thread_create(joiner, &p, &id) ||
        !await_state(id, SCENE_THREAD_BLOCKED) || scene_thread_reap(p.id)) {
        return false;
    }
    __atomic_store_n(&finish, true, __ATOMIC_RELEASE);
    return await_exit(id) && p.valid && scene_thread_reap(id) &&
        !scene_thread_get_info(p.id, &info);
}

static uint32_t slice_seen;
static size_t slice_cpus[SCENE_BOOT_MAX_CPUS];
static size_t used;

static void slice_probe(size_t index, void *context) {
    if (context == probes && scene_thread_current()) {
        slice_cpus[index] = scene_cpu_current();
        (void)__atomic_fetch_add(&slice_seen, BIT(index), __ATOMIC_RELAXED);
    }
}

static void run_slices(void *context) {
    used = scene_thread_parallel_for(slice_probe, context);
}

static void noop(void *context) {
    (void)context;
}

static bool check_slices(size_t room) {
    scene_thread_id caller;
    scene_thread_id occupied[SCENE_THREAD_CAPACITY];
    const size_t fill = SCENE_THREAD_CAPACITY - 1U - room;
    for (size_t i = 0; i < fill; ++i) {
        if (!scene_thread_create(noop, 0, &occupied[i])) {
            return false;
        }
    }
    used = slice_seen = 0;
    if (!scene_thread_create(run_slices, probes, &caller) || !await_exit(caller) ||
        !scene_thread_reap(caller) || used != room + 1U ||
        slice_seen != BIT(scene_cpu_count()) - 1U) {
        return false;
    }
    for (size_t i = 0; i < scene_cpu_count(); ++i) {
        if (slice_cpus[i] != (i <= room ? i : 0)) {
            return false;
        }
    }
    for (size_t i = 0; i < fill; ++i) {
        if (!await_exit(occupied[i]) || !scene_thread_reap(occupied[i])) {
            return false;
        }
    }
    return true;
}

bool scene_test_parallel(void) {
    const uint64_t free = scene_physical_free_pages();
    const size_t tables = scene_paging_owned_table_count();
    const size_t heap = scene_heap_committed_pages();
    const uint32_t mask = scene_thread_parallel_cpus();
    scene_thread_id invalid;
    if (mask != BIT(scene_cpu_count()) - 2U ||
        scene_thread_create_parallel(spin, 0, SCENE_THREAD_PRIORITY_NORMAL, mask, &invalid) ||
        !scene_thread_preemption_start(1) || !check_preemption(mask)) {
        scene_panic("AP preemption test failed");
    }
    scene_log_line("AP timer preemption, nested deferral and jobs: verified");
    if (!check_watchdog()) {
        scene_panic("AP watchdog or rearm failed");
    }
    scene_log_line("PIT watchdog recovered stopped AP timer: verified");
    if (!check_balance(mask)) {
        scene_panic("AP balance test failed");
    }
    scene_log_line("AP load distribution, affinity, registers and heap: verified");
    scene_log_line("Unpinned TSS stack snapshots across dispatch: verified");
    if (scene_cpu_count() > 2) {
        scene_log_line("AP migration through every secondary CPU: verified");
    }
    if (!check_slices(0) || !check_slices(1) || !check_slices(scene_cpu_count() - 1U)) {
        scene_panic("Parallel slices or capacity fallback failed");
    }
    scene_log_line("Full, partial and exhausted worker slots: verified");
    if (!check_join()) {
        scene_panic("BSP join of AP worker failed");
    }
    if (!scene_test_parallel_wait() || !scene_thread_preemption_stop() ||
        scene_thread_count() != 1 || scene_physical_free_pages() != free ||
        scene_paging_owned_table_count() != tables || scene_heap_committed_pages() != heap ||
        scene_heap_allocated_bytes()) {
        return false;
    }
    scene_log_line("AP exit, BSP join and stack reclamation: verified");
    return true;
}
