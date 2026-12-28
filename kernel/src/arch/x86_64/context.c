#include <scene/arch.h>
#include <scene/descriptors.h>

_Static_assert(offsetof(struct scene_arch_context, saved_stack) == 0,
    "context.asm expects saved_stack first");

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
