#include "smp.h"
#include "../arch/x86_64/apic.h"

#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/descriptors.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/slab.h>
#include <scene/thread.h>

#define ROUNDS 16U
#define STRIDE (SCENE_PAGE_SIZE * 3U)
#define SHARED UINT64_C(0xffffb20000000000)
#define HEAP_BYTES (SCENE_PAGE_SIZE * 5U + 17U)

struct record {
    uintptr_t stack;
    uintptr_t entry;
    uint64_t frame;
    volatile uint8_t *bytes;
    volatile uint64_t *object;
    uint32_t apic_id, uid;
    bool complete;
};

static struct record records[SCENE_BOOT_MAX_CPUS];
static struct scene_slab_cache cache = SCENE_SLAB_CACHE(uint64_t);
static uint64_t root;
static uint64_t round;

static uintptr_t scratch(size_t index) {
    return SHARED + STRIDE * index;
}

static uint64_t tag(size_t index) {
    return (round + 1U) * 100U + index;
}

static void identify(size_t cpu, void *context) {
    struct record *r = &records[cpu];
    r->stack = (uintptr_t)&r;
    r->entry = scene_arch_kernel_stack_top();
    r->complete = context == records && scene_arch_interrupts_enabled() &&
        scene_cpu_current() == cpu && scene_paging_root() == root &&
        scene_cpu_identity(cpu, &r->apic_id, &r->uid) &&
        r->apic_id == scene_arch_apic_current() &&
        !scene_cpu_run_all(identify, 0);
}

static bool all_complete(void) {
    bool passed = true;
    for (size_t i = 0; i < scene_cpu_count(); ++i) {
        if (!records[i].complete) {
            passed = false;
        }
        records[i].complete = false;
    }
    return passed && scene_arch_interrupts_enabled() && scene_thread_preempt_depth() == 0;
}

static bool check_cpus(void) {
    root = scene_paging_root();
    uint32_t id = 33, uid = 42;
    if (scene_cpu_identity(scene_cpu_count(), &id, &uid) || scene_cpu_identity(0, 0, &uid) ||
            scene_cpu_identity(0, &id, &id) || id != 33 || uid != 42) {
        return false;
    }
    if (scene_cpu_count() < 2U || scene_cpu_current() != 0 || scene_cpu_run_all(0, 0) ||
        !scene_cpu_run_all(identify, records) || !all_complete()) {
        return false;
    }
    for (size_t i = 0; i < scene_cpu_count(); ++i) {
        for (size_t j = 0; j < i; ++j) {
            if (records[i].apic_id == records[j].apic_id || records[i].uid == records[j].uid ||
                    records[i].entry == records[j].entry ||
                records[i].stack / SCENE_PAGE_SIZE == records[j].stack / SCENE_PAGE_SIZE) {
                return false;
            }
        }
    }
    return true;
}

struct clock_relay {
    size_t step;
    uint64_t previous;
    uint64_t deadline;
    bool failed;
};

static void relay_clock(size_t cpu, void *context) {
    struct clock_relay *relay = context;
    const size_t count = scene_cpu_count();
    for (size_t turn = cpu; turn < 16U * count; turn += count) {
        while (__atomic_load_n(&relay->step, __ATOMIC_ACQUIRE) != turn) {
            if (__atomic_load_n(&relay->failed, __ATOMIC_ACQUIRE)) {
                return;
            }
            if (scene_clock_monotonic_ns() >= relay->deadline) {
                __atomic_store_n(&relay->failed, true, __ATOMIC_RELEASE);
                return;
            }
            scene_arch_cpu_relax();
        }
        const uint64_t now = scene_clock_monotonic_ns();
        if (now < relay->previous || now == UINT64_MAX) {
            __atomic_store_n(&relay->failed, true, __ATOMIC_RELEASE);
            return;
        }
        relay->previous = now;
        __atomic_store_n(&relay->step, turn + 1U, __ATOMIC_RELEASE);
    }
}

static bool check_clock(void) {
    struct scene_clock_cpu_sync sample = {.correction_ticks = 42};
    const size_t count = scene_cpu_count();
    if (scene_clock_get_cpu_sync(count, &sample) || sample.correction_ticks != 42 ||
        scene_clock_get_cpu_sync(0, 0)) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!scene_clock_get_cpu_sync(i, &sample)) {
            return false;
        }
        if (i == 0 || scene_arch_hpet_ready()) {
            if (sample.correction_ticks != 0 || sample.round_trip_ticks != 0) {
                return false;
            }
        } else if (!sample.round_trip_ticks || sample.round_trip_ticks == UINT64_MAX) {
            return false;
        }
    }
    const uint64_t start = scene_clock_monotonic_ns();
    struct clock_relay relay = {.previous = start, .deadline = start + UINT64_C(2000000000)};
    return scene_cpu_run_all(relay_clock, &relay) && !relay.failed && relay.step == count * 16U &&
        relay.previous > start && scene_clock_monotonic_ns() >= relay.previous;
}

static void acquire(size_t cpu, void *context) {
    (void)context;
    struct record *r = &records[cpu];
    const uint64_t flags = scene_arch_interrupts_save();
    const bool allocated = scene_physical_allocate_contiguous(3U, 4U, &r->frame);
    const bool preserved = !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(flags);
    if (!allocated || !preserved || r->frame % (4U * SCENE_PAGE_SIZE) != 0 ||
        !scene_paging_map(scratch(cpu), r->frame, SCENE_PAGE_WRITABLE)) {
        return;
    }
    r->object = scene_slab_allocate(&cache);
    r->bytes = scene_heap_allocate(HEAP_BYTES, 64U);
    if (r->object == 0 || *r->object != 0 || r->bytes == 0 ||
        (uintptr_t)r->bytes % 64U != 0) {
        return;
    }
    *r->object = tag(cpu);
    r->bytes[0] = (uint8_t)tag(cpu);
    r->bytes[HEAP_BYTES - 1U] = (uint8_t)~tag(cpu);
    *(volatile uint64_t *)scratch(cpu) = ~tag(cpu);
    r->complete = scene_arch_interrupts_enabled();
}

static void check_peer(size_t cpu, void *context) {
    (void)context;
    struct record *own = &records[cpu];
    for (size_t i = 0; i < scene_cpu_count(); ++i) {
        const struct record *r = &records[i];
        uint64_t frame;
        if (!scene_paging_translate(scratch(i), &frame) || frame != r->frame ||
            *(volatile uint64_t *)scratch(i) != ~tag(i) ||
            r->bytes[0] != (uint8_t)tag(i) || r->bytes[HEAP_BYTES - 1U] != (uint8_t)~tag(i) ||
            *r->object != tag(i) || (i != cpu &&
                (own->frame == r->frame || own->object == r->object ||
                ((uintptr_t)own->bytes < (uintptr_t)r->bytes + HEAP_BYTES &&
                 (uintptr_t)r->bytes < (uintptr_t)own->bytes + HEAP_BYTES)))) {
            return;
        }
    }
    own->complete = true;
}

static void release_peer(size_t cpu, void *context) {
    (void)context;
    const size_t peer = (cpu + 1U) % scene_cpu_count();
    struct record *r = &records[peer];
    uint64_t frame;
    /* IF-clear contenders must service invalidations from the current
     * ticket owner. Otherwise reclaiming an empty table can deadlock. */
    const uint64_t flags = scene_arch_interrupts_save();
    records[cpu].complete = scene_heap_free((void *)r->bytes) &&
        scene_slab_free(&cache, (void *)r->object) &&
        scene_paging_unmap(scratch(peer), &frame) && frame == r->frame &&
        scene_physical_free_contiguous(frame, 3U) && !scene_arch_interrupts_enabled();
    scene_arch_interrupts_restore(flags);
}

static bool exercise(void) {
    for (round = 0; round < ROUNDS; ++round) {
        if (!scene_cpu_run_all(acquire, 0) || !all_complete() ||
            scene_slab_stats().objects != scene_cpu_count() ||
            !scene_cpu_run_all(check_peer, 0) || !all_complete() ||
            !scene_cpu_run_all(release_peer, 0) || !all_complete()) {
            return false;
        }
    }
    return true;
}

static void read_alias(size_t cpu, void *context) {
    const uint64_t *expected = context;
    records[cpu].complete = *(volatile uint64_t *)(uintptr_t)SHARED == *expected;
}

static void remove_alias(size_t cpu, void *context) {
    const uint64_t *expected = context;
    uint64_t frame;
    records[cpu].complete = cpu != round % scene_cpu_count() ||
        (scene_paging_unmap(SHARED, &frame) && frame == *expected);
}

static bool remap(void) {
    uint64_t frames[2];
    if (!scene_physical_allocate(&frames[0]) || !scene_physical_allocate(&frames[1])) {
        return false;
    }
    for (round = 0; round < ROUNDS; ++round) {
        uint64_t *frame = &frames[round % 2U];
        uint64_t value = tag(0);
        if (!scene_paging_map(SHARED, *frame, SCENE_PAGE_WRITABLE)) {
            return false;
        }
        *(volatile uint64_t *)(uintptr_t)SHARED = value;
        if (!scene_cpu_run_all(read_alias, &value) || !all_complete() ||
            !scene_cpu_run_all(remove_alias, frame) || !all_complete()) {
            return false;
        }
    }
    return scene_physical_free(frames[0]) && scene_physical_free(frames[1]);
}

bool scene_test_smp(void) {
    const uint64_t free = scene_physical_free_pages();
    const size_t tables = scene_paging_owned_table_count();
    const size_t heap = scene_heap_committed_pages();
    if (!scene_test_madt() || !check_cpus()) {
        return false;
    }
    scene_log_line("MADT processor identities, overrides and GSI ranges: verified");
    scene_log_line("Independent AP stacks and shared kernel root: verified");
    if (!check_clock()) {
        return false;
    }
    scene_log_line("Monotonic clock handoff across all CPUs: verified");
    if (!exercise() || scene_physical_free_pages() != free ||
        scene_paging_owned_table_count() != tables || scene_heap_committed_pages() != heap ||
        scene_heap_allocated_bytes() != 0 || scene_slab_stats().pages != 0) {
        return false;
    }
    scene_log_line("Concurrent heap, slab and physical allocations: verified");
    if (!remap() || scene_physical_free_pages() != free ||
        scene_paging_owned_table_count() != tables) {
        return false;
    }
    scene_log_line("Remote TLB invalidation and frame reuse: verified");
    return true;
}
