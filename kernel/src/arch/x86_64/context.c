#include <scene/arch.h>
#include <scene/descriptors.h>
#include <scene/memory.h>

#include "cpuid.h"

_Static_assert(offsetof(struct scene_arch_context, saved_stack) == 0,
    "context.asm expects saved_stack first");
_Static_assert(offsetof(struct scene_arch_context, fx) == 16 &&
    _Alignof(struct scene_arch_context) >= 16, "FXSAVE64 alignment and offset");
_Static_assert(offsetof(struct scene_arch_context, fs_base) == 528 &&
    offsetof(struct scene_arch_context, gs_base) == 536 &&
    offsetof(struct scene_arch_context, fs_selector) == 544 &&
    offsetof(struct scene_arch_context, gs_selector) == 546, "FS/GS switch offsets");

/* Empty x87 stack, round to nearest, exceptions masked. Seed all actual
 * registers too. FNINIT alone leaves the underlying data registers intact. */
_Alignas(16) static const uint8_t initial_fx[512] = {
    [0] = 0x7f, [1] = 0x03, [24] = 0x80, [25] = 0x1f
};

bool scene_arch_context_init(void) {
    const uint32_t required = (1U << 0) | (1U << 23) | (1U << 24) | (1U << 25) | (1U << 26);
    if (scene_arch_interrupts_enabled() || read_cpuid(0).eax < 1U ||
        (read_cpuid(1).edx & required) != required) {
        return false;
    }
    uint64_t cr0, cr4;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));
    /* MP and NE on, EM and TS off. Enable FXSR and SIMD faults. No extended
     * state outside the FXSAVE64 image may be enabled for user code. */
    cr0 = (cr0 | UINT64_C(0x22)) & ~UINT64_C(0x0c);
    cr4 = (cr4 | UINT64_C(0x600)) & ~((UINT64_C(1) << 18) | (UINT64_C(1) << 16));
    __asm__ volatile ("mov %0, %%cr0; mov %1, %%cr4; fninit; fxrstor64 (%2)"
        : : "r"(cr0), "r"(cr4), "r"(initial_fx) : "memory");
    uint64_t actual0, actual4;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(actual0));
    __asm__ volatile ("mov %%cr4, %0" : "=r"(actual4));
    return actual0 == cr0 && actual4 == cr4;
}

extern void scene_arch_swap_stacks(
    struct scene_arch_context *previous, const struct scene_arch_context *next
);

bool scene_arch_context_prepare(
    struct scene_arch_context *context,
    uintptr_t stack_bottom,
    size_t stack_size,
    void (*entry)(void)
) {
    if (context == 0 || entry == 0 || stack_bottom == 0 ||
        (stack_bottom & 15U) != 0 || (stack_size & 15U) != 0 ||
        stack_size < 64U || stack_bottom > UINTPTR_MAX - stack_size) {
        return false;
    }
    /* context.asm pops six callee-saved GPRs, then RET enters the trampoline.
     * The final unused slot leaves RSP + 8 aligned to 16 at C function entry. */
    uint64_t *frame = (uint64_t *)(stack_bottom + stack_size - 64U);
    for (size_t index = 0; index < 8U; ++index) {
        frame[index] = 0;
    }
    frame[6] = (uint64_t)(uintptr_t)entry;
    context->saved_stack = (uintptr_t)frame;
    context->kernel_stack_top = stack_bottom + stack_size;
    memcpy(context->fx, initial_fx, sizeof(context->fx));
    context->fs_base = 0;
    context->gs_base = 0;
    context->fs_selector = 0;
    context->gs_selector = 0;
    return true;
}

void scene_arch_context_switch(
    struct scene_arch_context *previous, const struct scene_arch_context *next
) {
    /* The saved continuation moves on every switch. The privilege-entry
     * stack stays at the exclusive top, independent of the saved RSP. */
    scene_arch_select_kernel_stack(next->kernel_stack_top);
    scene_arch_swap_stacks(previous, next);
}
