#include "address_space.h"

#include <scene/address_space.h>
#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/cpu.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/thread.h>
#include <scene/timer.h>

#define USER_BASE UINT64_C(0x400000)
#define USER_RW (SCENE_PAGE_USER | SCENE_PAGE_WRITABLE)
#define USER_RX (SCENE_PAGE_USER | SCENE_PAGE_EXECUTABLE)
#define SHARED_PAGE UINT64_C(0xffffc40000000000)

static bool release_mapping(uintptr_t address) {
    uint64_t frame;
    return scene_paging_unmap(address, &frame) && scene_physical_free(frame) &&
        !scene_paging_translate(address, &frame);
}

static bool kernel_tables(void) {
    const size_t tables = scene_paging_owned_table_count();
    const uint64_t free = scene_physical_free_pages();
    scene_space_id first, second;
    if (!scene_space_create(&first) || !scene_test_kernel_branch(SHARED_PAGE, false)) {
        return false;
    }
    for (size_t limit = 0; limit < 4U; ++limit) {
        scene_test_space_allocation_limit(limit);
        const bool mapped = scene_paging_map_new(SHARED_PAGE, SCENE_PAGE_WRITABLE);
        scene_test_space_allocation_limit(SIZE_MAX);
        if (mapped || !scene_test_kernel_branch(SHARED_PAGE, false) ||
            scene_physical_free_pages() != free - 1U ||
            scene_paging_owned_table_count() != tables + 1U) {
            return false;
        }
    }
    const uintptr_t adjacent = SHARED_PAGE + SCENE_PAGE_SIZE;
    const uintptr_t other_pt = SHARED_PAGE + (1U << 21U);
    const uintptr_t other_pd = SHARED_PAGE + (1U << 30U);
    if (!scene_paging_map_new(SHARED_PAGE, SCENE_PAGE_WRITABLE) ||
        !scene_space_create(&second) || !scene_test_kernel_branch(SHARED_PAGE, true) ||
        !scene_paging_map_new(adjacent, SCENE_PAGE_WRITABLE) ||
        !scene_paging_map_new(other_pt, SCENE_PAGE_WRITABLE) ||
        !scene_paging_map_new(other_pd, SCENE_PAGE_WRITABLE) ||
        scene_paging_owned_table_count() != tables + 8U ||
        scene_physical_free_pages() != free - 12U) {
        return false;
    }
    volatile uint64_t *word = (volatile uint64_t *)other_pd;
    *word = UINT64_C(0xfeed1234);
    if (!release_mapping(SHARED_PAGE) || scene_paging_owned_table_count() != tables + 8U ||
        !release_mapping(adjacent) || scene_paging_owned_table_count() != tables + 7U ||
        !release_mapping(other_pt) || scene_paging_owned_table_count() != tables + 5U ||
        *word != UINT64_C(0xfeed1234) || !scene_test_kernel_branch(SHARED_PAGE, true) ||
        !release_mapping(other_pd) || !scene_test_kernel_branch(SHARED_PAGE, false) ||
        scene_physical_free_pages() != free - 2U ||
        scene_paging_owned_table_count() != tables + 2U) {
        return false;
    }
    return scene_space_destroy(first) && scene_space_destroy(second) &&
        scene_physical_free_pages() == free && scene_paging_owned_table_count() == tables;
}

static bool mapping_lifetime(void) {
    const uint64_t before = scene_physical_free_pages();
    const size_t heap = scene_heap_allocated_bytes();
    scene_space_id space = UINT64_MAX;
    scene_test_space_allocation_limit(0);
    const bool failed = !scene_space_create(&space) && space == UINT64_MAX &&
        scene_heap_allocated_bytes() == heap && scene_physical_free_pages() == before;
    scene_test_space_allocation_limit(SIZE_MAX);
    if (!failed || !scene_space_create(&space) || space == 0 ||
        scene_space_create(0) || scene_space_destroy(0) ||
        scene_space_map(space, 0, USER_RW, 0, 0) ||
        scene_space_map(space, USER_BASE + 1U, USER_RW, 0, 0) ||
        scene_space_map(space, USER_BASE, USER_RX | USER_RW, 0, 0) ||
        scene_space_map(space, USER_BASE, SCENE_PAGE_WRITABLE, 0, 0) ||
        scene_space_map(space, SHARED_PAGE, USER_RW, 0, 0) ||
        scene_space_map(space, USER_BASE, USER_RW, 0, 1) ||
        scene_space_unmap(space, SHARED_PAGE) || scene_physical_free_pages() != before - 1U) {
        return false;
    }
    uint64_t frame = UINT64_MAX;
    uint64_t flags = UINT64_MAX;
    /* Fail the leaf allocation and each of the three new table allocations. */
    for (size_t limit = 0; limit < 4U; ++limit) {
        scene_test_space_allocation_limit(limit);
        const bool result = scene_space_map(space, USER_BASE, USER_RW, 0, 0);
        scene_test_space_allocation_limit(SIZE_MAX);
        if (result || scene_space_query(space, USER_BASE, &frame, &flags) ||
            frame != UINT64_MAX || flags != UINT64_MAX ||
            scene_physical_free_pages() != before - 1U) {
            return false;
        }
    }
    if (!scene_space_map(space, USER_BASE, USER_RW, 0, 0) ||
        scene_space_map(space, USER_BASE, USER_RX, 0, 0) ||
        scene_physical_free_pages() != before - 5U ||
        !scene_space_map(space, USER_BASE + SCENE_PAGE_SIZE, USER_RX, 0, 0) ||
        !scene_space_unmap(space, USER_BASE) || scene_space_unmap(space, USER_BASE) ||
        !scene_space_query(space, USER_BASE + SCENE_PAGE_SIZE, &frame, &flags) ||
        flags != USER_RX || scene_physical_free_pages() != before - 5U ||
        !scene_space_unmap(space, USER_BASE + SCENE_PAGE_SIZE) ||
        scene_physical_free_pages() != before - 1U) {
        return false;
    }
    const uintptr_t addresses[] = {
        USER_BASE, USER_BASE + (1U << 21U), UINT64_C(0x40000000),
        SCENE_USER_LIMIT - SCENE_PAGE_SIZE
    };
    for (size_t i = 0; i < sizeof(addresses) / sizeof(addresses[0]); ++i) {
        if (!scene_space_map(space, addresses[i], USER_RW, 0, 0)) {
            return false;
        }
    }
    return scene_space_destroy(space) && !scene_space_destroy(space) &&
        !scene_space_query(space, USER_BASE, &frame, &flags) &&
        scene_physical_free_pages() == before && scene_heap_allocated_bytes() == heap;
}

struct remote_copy {
    scene_space_id space;
    bool checked[SCENE_BOOT_MAX_CPUS];
};

static void check_remote_copy(size_t cpu, void *context) {
    struct remote_copy *copy = context;
    const uintptr_t address = USER_BASE + SCENE_PAGE_SIZE - 3U;
    const uint64_t replacement = UINT64_MAX;
    uint64_t word;
    copy->checked[cpu] = (!cpu ||
        !scene_space_write(copy->space, address, &replacement, sizeof(replacement))) &&
        scene_space_read(copy->space, address, &word, sizeof(word)) &&
        word == UINT64_C(0x0123456789abcdef);
}

static bool check_copies(void) {
    scene_space_id space;
    const uint64_t before = scene_physical_free_pages();
    const uintptr_t end = USER_BASE + SCENE_PAGE_SIZE;
    const uint64_t value = UINT64_C(0x0123456789abcdef);
    uint64_t out = UINT64_MAX;
    if (!scene_space_create(&space) || !scene_space_map(space, USER_BASE, USER_RW, 0, 0) ||
        scene_space_read(space, end - 4U, &out, sizeof(out)) || out != UINT64_MAX ||
        !scene_space_map(space, end, USER_RX, &value, sizeof(value)) ||
        scene_space_write(space, end - 4U, &value, sizeof(value)) ||
        !scene_space_read(space, end - 8U, &out, sizeof(out)) || out != 0 ||
        !scene_space_read(space, end, &out, sizeof(out)) || out != value ||
        !scene_space_read(space, end + sizeof(value), &out, sizeof(out)) || out != 0 ||
        scene_space_write(space, USER_BASE, 0, sizeof(value)) ||
        scene_space_read(space, USER_BASE, (void *)USER_BASE, sizeof(value)) ||
        scene_space_read(space, USER_BASE, &out, SIZE_MAX) ||
        scene_space_read(space, SCENE_USER_LIMIT - 1U, &out, 2U) ||
        scene_space_read(space, SHARED_PAGE, &out, sizeof(out)) ||
        !scene_space_unmap(space, end) || !scene_space_map(space, end, USER_RW, 0, 0) ||
        !scene_space_write(space, end - 3U, &value, sizeof(value)) ||
        !scene_space_read(space, end - 3U, &out, sizeof(out)) || out != value) {
        return false;
    }
    struct remote_copy copy = {.space = space};
    if (!scene_cpu_run_all(check_remote_copy, &copy)) {
        return false;
    }
    for (size_t cpu = 0; cpu < scene_cpu_count(); ++cpu) {
        if (!copy.checked[cpu]) {
            return false;
        }
    }
    return scene_space_destroy(space) && scene_physical_free_pages() == before;
}

static void shared_worker(void *context) {
    const scene_space_id id = *(const scene_space_id *)context;
    volatile uint64_t *word = (volatile uint64_t *)USER_BASE;
    if (scene_space_current() != id || *word > 1U) {
        scene_panic("Incorrect shared worker mapping");
    }
    ++*word;
    if (!scene_thread_yield() || *word != 2U || scene_space_current() != id) {
        scene_panic("Shared worker write not visible");
    }
}

static bool check_shared_lifetime(void) {
    scene_space_id space;
    scene_thread_id first = UINT64_MAX;
    scene_thread_id second;
    const uint64_t before = scene_physical_free_pages();
    /* Fail the first stack allocation after acquiring a private reference. */
    if (!scene_space_create(&space)) {
        return false;
    }
    scene_test_space_allocation_limit(0);
    const bool rejected = !scene_thread_create_in_space(space, shared_worker, &space,
        SCENE_THREAD_PRIORITY_NORMAL, &first);
    scene_test_space_allocation_limit(SIZE_MAX);
    if (!rejected || first != UINT64_MAX || !scene_space_destroy(space) ||
        scene_physical_free_pages() != before) {
        return false;
    }
    const scene_space_id stale = space;
    uint64_t value;
    return scene_space_create(&space) && space > stale &&
        !scene_space_map(stale, USER_BASE, USER_RW, 0, 0) &&
        scene_space_map(space, USER_BASE, USER_RW, 0, 0) &&
        scene_thread_create_in_space(space, shared_worker, &space,
            SCENE_THREAD_PRIORITY_NORMAL, &first) &&
        scene_thread_create_in_space(space, shared_worker, &space,
            SCENE_THREAD_PRIORITY_NORMAL, &second) &&
        scene_thread_yield() && scene_thread_yield() && scene_thread_reap(first) &&
        !scene_space_destroy(space) && scene_space_read(space, USER_BASE, &value, sizeof(value)) &&
        value == 2U && scene_thread_reap(second) && scene_space_destroy(space) &&
        scene_physical_free_pages() == before;
}

struct worker {
    scene_space_id space;
    scene_thread_id thread;
    uint64_t root;
    uint64_t seed;
    volatile unsigned visits;
    struct scene_wait_queue *queue;
    volatile bool ready;
    bool done;
};

static bool released(void *context) {
    const struct worker *worker = context;
    return worker->ready && scene_space_current() == worker->space;
}

static void private_worker(void *context) {
    struct worker *worker = context;
    volatile uint64_t *word = (volatile uint64_t *)USER_BASE;
    volatile uint64_t *shared = (volatile uint64_t *)SHARED_PAGE;
    uint64_t flags;
    worker->root = scene_paging_root();
    if (scene_space_current() != worker->space || *word != worker->seed ||
        !scene_paging_query_flags(SHARED_PAGE, &flags) || flags != SCENE_PAGE_WRITABLE ||
        scene_space_destroy(worker->space) || scene_paging_unmap(USER_BASE, 0) ||
        scene_paging_map_new(USER_BASE + SCENE_PAGE_SIZE, USER_RW)) {
        return;
    }
    ++*shared;
    if (*shared == 2U) {
        /* Revoke and rebuild the branch on a private CR3 while its peer sleeps. */
        if (!release_mapping(SHARED_PAGE) || !scene_test_kernel_branch(SHARED_PAGE, false) ||
            !scene_paging_map_new(SHARED_PAGE, SCENE_PAGE_WRITABLE) ||
            !scene_test_kernel_branch(SHARED_PAGE, true) || *shared != 0) {
            return;
        }
        *shared = 2U;
    }
    *word = ~worker->seed;
    if (!scene_thread_wait(worker->queue, released, worker) || !scene_thread_yield() ||
        scene_space_current() != worker->space || worker->root != scene_paging_root() ||
        *word != ~worker->seed || *shared != 2U) {
        return;
    }
    worker->done = true;
}

static void busy_worker(void *context) {
    struct worker *worker = context;
    volatile uint64_t *word = (volatile uint64_t *)USER_BASE;
    const uint64_t start = scene_timer_ticks();
    worker->root = scene_paging_root();
    while (!worker->ready) {
        if (*word != worker->seed + worker->visits || scene_space_current() != worker->space ||
            scene_paging_root() != worker->root || scene_timer_ticks() - start > 100U) {
            return;
        }
        ++*word;
        ++worker->visits;
    }
    worker->done = *word == worker->seed + worker->visits;
}

static bool run_pair(bool preempt) {
    const uint64_t kernel = scene_paging_root();
    struct worker workers[2];
    struct scene_wait_queue queue = {0};
    uint64_t frames[2];
    if (preempt && !scene_thread_preemption_start(1U)) {
        return false;
    }
    for (size_t i = 0; i < 2U; ++i) {
        struct worker *w = &workers[i];
        w->seed = UINT64_C(0x5a5a000000000000) * (i + 1U);
        w->queue = &queue;
        w->ready = false;
        w->done = false;
        w->visits = 0;
        w->root = 0;
        uint64_t flags;
        if (!scene_space_create(&w->space) ||
            !scene_space_map(w->space, USER_BASE, USER_RW, &w->seed, sizeof(w->seed)) ||
            !scene_space_query(w->space, USER_BASE, &frames[i], &flags) || flags != USER_RW ||
            !scene_thread_create_in_space(w->space, preempt ? busy_worker : private_worker,
                w, SCENE_THREAD_PRIORITY_NORMAL, &w->thread) || scene_space_destroy(w->space)) {
            return false;
        }
    }
    /* Create a new kernel top-level branch after both roots exist. */
    uint64_t physical;
    if (frames[0] == frames[1] || scene_paging_translate(USER_BASE, &physical) ||
        !scene_paging_map_new(SHARED_PAGE, SCENE_PAGE_WRITABLE) || !scene_thread_yield()) {
        return false;
    }
    if (preempt) {
        struct scene_preemption_info info;
        for (unsigned i = 0; i < 4U; ++i) {
            if (!scene_thread_yield()) {
                return false;
            }
        }
        if (!scene_thread_preemption_get_info(&info) || info.timer_switches < 10U ||
            workers[0].visits == 0 || workers[1].visits == 0) {
            return false;
        }
    } else if (scene_wait_queue_pending(&queue) != 2U ||
        *(volatile uint64_t *)SHARED_PAGE != 2U || scene_space_destroy(workers[0].space) ||
        scene_wait_queue_wake_all(&queue) != 2U) {
        return false;
    }
    workers[0].ready = workers[1].ready = true;
    for (unsigned i = 0; i < 8U; ++i) {
        struct scene_thread_info first;
        struct scene_thread_info second;
        if (!scene_thread_get_info(workers[0].thread, &first) ||
            !scene_thread_get_info(workers[1].thread, &second)) {
            return false;
        }
        if (first.state == SCENE_THREAD_EXITED && second.state == SCENE_THREAD_EXITED) {
            break;
        }
        if (!scene_thread_yield()) {
            return false;
        }
    }
    if (scene_space_current() != SCENE_KERNEL_SPACE || scene_paging_root() != kernel ||
        workers[0].root == workers[1].root || workers[0].root == kernel ||
        workers[1].root == kernel || !scene_paging_unmap(SHARED_PAGE, &physical) ||
        !scene_physical_free(physical)) {
        return false;
    }
    for (size_t i = 0; i < 2U; ++i) {
        struct worker *w = &workers[i];
        scene_thread_id untouched = UINT64_MAX;
        if (!w->done || scene_space_destroy(w->space) ||
            !scene_thread_reap(w->thread) || !scene_space_destroy(w->space) ||
            scene_thread_create_in_space(w->space, private_worker, w,
                SCENE_THREAD_PRIORITY_NORMAL, &untouched) || untouched != UINT64_MAX) {
            return false;
        }
    }
    return (!preempt || scene_thread_preemption_stop()) && scene_thread_count() == 1U;
}

bool scene_space_self_test(void) {
    const uint64_t before = scene_physical_free_pages();
    const size_t tables = scene_paging_owned_table_count();
    if (!kernel_tables()) {
        return false;
    }
    scene_log_line("Shared kernel table pruning and root synchronization: verified");
    if (!mapping_lifetime()) {
        return false;
    }
    scene_log_line("Private mapping rollback and table reclamation: verified");
    if (!check_copies()) {
        return false;
    }
    scene_log_line("Cross-page user copy validation: verified");
    if (!run_pair(false)) {
        return false;
    }
    scene_log_line("Private roots, shared kernel and blocked lifetime: verified");
    const size_t heap = scene_heap_allocated_bytes();
    if (!check_shared_lifetime()) {
        return false;
    }
    scene_log_line("Shared address space pins and creation rollback: verified");
    if (!run_pair(true) || !run_pair(false) || scene_physical_free_pages() != before ||
        scene_paging_owned_table_count() != tables ||
        scene_heap_allocated_bytes() != heap || !scene_arch_interrupts_enabled()) {
        return false;
    }
    scene_log_line("Timer preemption across private roots: verified");
    return true;
}
