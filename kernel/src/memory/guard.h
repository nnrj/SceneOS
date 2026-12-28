#ifndef SCENE_MEMORY_GUARD_H
#define SCENE_MEMORY_GUARD_H

#include <scene/arch.h>
#include <scene/log.h>
#include <scene/thread.h>

/* Serialize one memory operation against BSP worker preemption. Boot and
 * IF-clear scheduler paths are already serialized. Heap growth nests paging
 * and physical allocation, so only the outermost caller owns a new level.
 * Never allocate or change mappings in an IRQ, NMI, or exception handler. */
static inline bool scene_memory_guard_enter(void) {
    if (scene_thread_current() == 0 || !scene_arch_interrupts_enabled() ||
        scene_thread_preempt_depth() != 0) {
        return false;
    }
    if (!scene_thread_preempt_disable()) {
        scene_panic("Memory scheduling exclusion failed");
    }
    return true;
}

static inline void scene_memory_guard_leave(bool acquired) {
    if (acquired && !scene_thread_preempt_enable()) {
        scene_panic("Unbalanced memory scheduling exclusion");
    }
}

#endif
