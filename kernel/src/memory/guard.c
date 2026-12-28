#include "guard.h"

#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/cpu.h>
#include <scene/log.h>
#include <scene/thread.h>

/* A ticket covers the whole heap -> paging -> physical chain. Exclude
 * preemption before indexing local state. APs execute non-scheduling jobs
 * and must never inspect the BSP's current thread. */
static unsigned next_ticket;
static unsigned serving;
static unsigned depth[SCENE_BOOT_MAX_CPUS];

bool scene_memory_guard_enter(void) {
    const size_t cpu = scene_cpu_current();
    const bool interrupts = scene_arch_interrupts_enabled();
    const bool acquired = cpu == 0 && interrupts &&
        scene_thread_current() != 0 && scene_thread_preempt_depth() == 0;
    if (acquired && !scene_thread_preempt_disable()) {
        scene_panic("Memory scheduling exclusion failed");
    }
    if (depth[cpu]++ == 0 && scene_cpu_count() > 1U) {
        const unsigned ticket = __atomic_fetch_add(&next_ticket, 1U, __ATOMIC_RELAXED);
        while (__atomic_load_n(&serving, __ATOMIC_ACQUIRE) != ticket) {
            if (!interrupts) {
                scene_arch_poll_invalidation();
            }
            scene_arch_cpu_relax();
        }
    }
    return acquired;
}

void scene_memory_guard_leave(bool acquired) {
    const size_t cpu = scene_cpu_current();
    if (depth[cpu] == 0) {
        scene_panic("Unbalanced memory lock");
    }
    if (--depth[cpu] == 0 && scene_cpu_count() > 1U) {
        (void)__atomic_fetch_add(&serving, 1U, __ATOMIC_RELEASE);
    }
    if (acquired && !scene_thread_preempt_enable()) {
        scene_panic("Unbalanced memory scheduling exclusion");
    }
}
