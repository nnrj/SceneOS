#include "apic.h"
#include "smp.h"
#include "../../core/clock_internal.h"
#include "../../core/thread_internal.h"

#include <scene/address_space.h>
#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/exceptions.h>
#include <scene/interrupts.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/thread.h>

#define CPU_WAIT_NS UINT64_C(3000000000)

struct cpu_state {
    uint32_t apic_id, uid;
    bool online;
    bool pending;
    uintptr_t invalidate;
};

static struct cpu_state cpus[SCENE_BOOT_MAX_CPUS];
static uint8_t index_by_id[256];
static size_t online = 1;
static uint64_t kernel_cr3;
static bool initialized;
static bool running;
static scene_cpu_job current_job;
static void *current_context;

void scene_arch_cpu_relax(void) {
    __asm__ volatile ("pause" : : : "memory");
}

void scene_arch_store_fence(void) {
    __asm__ volatile ("sfence" : : : "memory");
}

void scene_arch_kick_cpu(size_t cpu) {
    if (cpu < online && cpu != scene_cpu_current()) {
        scene_arch_apic_send(cpus[cpu].apic_id, SCENE_WORK_VECTOR);
    }
}

bool scene_arch_job_pending(size_t cpu) {
    return __atomic_load_n(&cpus[cpu].pending, __ATOMIC_ACQUIRE);
}

size_t scene_cpu_count(void) {
    return online;
}

bool scene_cpu_identity(size_t index, uint32_t *apic_id, uint32_t *acpi_uid) {
    if (!initialized || !scene_arch_apic_ready() || index >= online ||
            !__atomic_load_n(&cpus[index].online, __ATOMIC_ACQUIRE) ||
            !apic_id || !acpi_uid || apic_id == acpi_uid) {
        return false;
    }
    *apic_id = cpus[index].apic_id;
    *acpi_uid = cpus[index].uid;
    return true;
}

size_t scene_cpu_current(void) {
    return online == 1U ? 0 : index_by_id[scene_arch_apic_current()];
}

_Noreturn void scene_arch_secondary_entry(size_t index) {
    scene_secondary_switch(index, scene_secondary_stack(index), kernel_cr3);
}

_Noreturn void scene_secondary_main(size_t index) {
    struct cpu_state *cpu = &cpus[index];
    scene_secondary_descriptors(index);
    scene_arch_idt_load();
    if (!scene_arch_apic_secondary(cpu->apic_id) || !scene_arch_context_init()) {
        scene_arch_halt_forever();
    }
    __atomic_store_n(&cpu->online, true, __ATOMIC_RELEASE);
    for (;;) {
        scene_arch_interrupts_disable();
        if (!scene_arch_job_pending(index)) {
            if (!scene_parallel_dispatch(index)) {
                scene_arch_enable_and_wait();
            }
            continue;
        }
        scene_arch_interrupts_enable();
        current_job(index, current_context);
        /* Include write-combining framebuffer stores before the join. */
        scene_arch_store_fence();
        __atomic_store_n(&cpu->pending, false, __ATOMIC_RELEASE);
    }
}

bool scene_cpu_init(const struct scene_boot_info *info) {
    if (initialized || info == 0 || info->cpu_count == 0 ||
        info->cpu_count > SCENE_BOOT_MAX_CPUS || !scene_paging_is_owned() ||
        !scene_clock_ready() || !scene_arch_interrupts_enabled()) {
        return false;
    }
    initialized = true;
    if (!scene_arch_apic_ready()) {
        return scene_clock_join_cpus();
    }
    const uint32_t bsp = scene_arch_apic_id();
    if (!scene_arch_apic_uid(bsp, &cpus[0].uid) ||
            (info->cpu_count > 1 && bsp != info->cpus[0].id)) {
        return false;
    }
    cpus[0].apic_id = bsp;
    cpus[0].online = true;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(kernel_cr3));
    const struct scene_boot_cpu *selected[SCENE_BOOT_MAX_CPUS];
    size_t count = 1;
    for (size_t i = 1; i < info->cpu_count; ++i) {
        const uint32_t id = info->cpus[i].id;
        if (id >= UINT8_MAX || id == bsp || index_by_id[id] != 0) {
            return false;
        }
        if (!scene_arch_apic_uid(id, &cpus[count].uid)) {
            scene_log_u64("Skipping CPU absent or disabled in MADT: ", id);
            continue;
        }
        index_by_id[id] = (uint8_t)count;
        cpus[count].apic_id = id;
        selected[count++] = &info->cpus[i];
    }
    online = count;
    for (size_t i = 1; i < online; ++i) {
        if (!scene_boot_start_cpu(selected[i], i)) {
            return false;
        }
        const uint64_t start = scene_clock_monotonic_ns();
        while (!__atomic_load_n(&cpus[i].online, __ATOMIC_ACQUIRE)) {
            if (scene_clock_monotonic_ns() - start > CPU_WAIT_NS) {
                return false;
            }
            scene_arch_cpu_relax();
        }
    }
    if (!scene_clock_join_cpus()) {
        return false;
    }
    scene_parallel_init();
    return true;
}

/* The sender holds the memory lock until all outstanding requests complete.
 * A recipient can also poll with IF clear while contending for that lock.
 * Never acquire the lock from an IPI handler. */
void scene_arch_poll_invalidation(void) {
    struct cpu_state *cpu = &cpus[scene_cpu_current()];
    const uintptr_t address = __atomic_load_n(&cpu->invalidate, __ATOMIC_ACQUIRE);
    if (address != 0) {
        __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory");
        __atomic_store_n(&cpu->invalidate, 0, __ATOMIC_RELEASE);
    }
}

void scene_smp_invalidate(uintptr_t address) {
    __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory");
    if (online == 1U || address < SCENE_USER_LIMIT) {
        return;
    }
    const size_t self = scene_cpu_current();
    for (size_t i = 0; i < online; ++i) {
        if (i != self) {
            __atomic_store_n(&cpus[i].invalidate, address, __ATOMIC_SEQ_CST);
            scene_arch_apic_send(cpus[i].apic_id, SCENE_TLB_VECTOR);
        }
    }
    const uint64_t start = scene_clock_monotonic_ns();
    for (size_t i = 0; i < online; ++i) {
        while (__atomic_load_n(&cpus[i].invalidate, __ATOMIC_ACQUIRE) != 0) {
            if (scene_clock_monotonic_ns() - start > CPU_WAIT_NS) {
                scene_panic("TLB shootdown timeout");
            }
            scene_arch_cpu_relax();
        }
    }
}

bool scene_cpu_run_all(scene_cpu_job job, void *context) {
    if (!initialized || job == 0 || scene_cpu_current() != 0 ||
        !scene_arch_interrupts_enabled() || !scene_thread_preempt_disable()) {
        return false;
    }
    if (running) {
        (void)scene_thread_preempt_enable();
        return false;
    }
    running = true;
    current_job = job;
    current_context = context;
    for (size_t i = 1; i < online; ++i) {
        __atomic_store_n(&cpus[i].pending, true, __ATOMIC_SEQ_CST);
        scene_arch_apic_send(cpus[i].apic_id, SCENE_WORK_VECTOR);
    }
    job(0, context);
    __asm__ volatile ("sfence" : : : "memory");
    const uint64_t start = scene_clock_monotonic_ns();
    for (size_t i = 1; i < online; ++i) {
        while (__atomic_load_n(&cpus[i].pending, __ATOMIC_ACQUIRE)) {
            if (scene_clock_monotonic_ns() - start > CPU_WAIT_NS) {
                scene_panic("CPU job failed to join");
            }
            scene_arch_cpu_relax();
        }
    }
    current_job = 0;
    current_context = 0;
    running = false;
    return scene_thread_preempt_enable();
}
