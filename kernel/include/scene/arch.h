#ifndef SCENE_ARCH_H
#define SCENE_ARCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct scene_boot_info;

_Noreturn void scene_arch_secondary_entry(size_t index);
void scene_arch_cpu_relax(void);
void scene_arch_poll_invalidation(void);
void scene_arch_kick_cpu(size_t cpu);
bool scene_arch_job_pending(size_t cpu);
void scene_arch_store_fence(void);

/* Architecture-owned continuation; core code must not inspect its contents. */
struct scene_arch_context {
    uintptr_t saved_stack;
    uintptr_t kernel_stack_top; /* Zero selects the boot CPU's entry stack. */
    _Alignas(16) uint8_t fx[512];
    uintptr_t fs_base;
    uintptr_t gs_base;
    uint16_t fs_selector;
    uint16_t gs_selector;
};

/* Called with IF clear before the first dispatch on a scheduling CPU. */
bool scene_arch_context_init(void);
bool scene_arch_context_prepare(
    struct scene_arch_context *context,
    uintptr_t stack_bottom,
    size_t stack_size,
    void (*entry)(void)
);
/* Caller keeps IF clear while selecting the entry stack and switching;
 * the resumed continuation restores IF. */
void scene_arch_context_switch(
    struct scene_arch_context *previous, const struct scene_arch_context *next
);
/* Discard the initial kernel continuation. The next trap uses TSS.RSP0. */
_Noreturn void scene_arch_enter_user(
    uintptr_t code, uintptr_t top, uint64_t argument, uintptr_t thread_pointer
);

/* Allocate a fixed-delivery message to the BSP. Handlers must tolerate
 * stale notifications and inspect their device before reporting work. */
typedef void (*scene_message_handler)(void *context);
struct scene_arch_message {
    uint64_t address;
    uint32_t data;
};
bool scene_arch_message_attach(scene_message_handler handler, void *context,
    struct scene_arch_message *message);
bool scene_arch_message_detach(scene_message_handler handler, void *context,
    const struct scene_arch_message *message);

bool scene_arch_irq_enable(uint32_t irq);
bool scene_arch_irq_disable(uint32_t irq);
uint64_t scene_arch_interrupts_save(void);
void scene_arch_interrupts_restore(uint64_t state);
bool scene_arch_interrupts_enabled(void);
/* Enter with local interrupts disabled. Enable and wait as one operation,
 * returning with interrupts enabled. Only for CPU idle paths. */
void scene_arch_enable_and_wait(void);
bool scene_arch_local_timer_available(void);
bool scene_arch_local_timer_always_running(void);
bool scene_arch_local_timer_pending(void);
bool scene_arch_local_timer_configure(
    uint32_t initial_count, bool periodic, bool masked
);
uint32_t scene_arch_local_timer_current_count(void);
void scene_arch_local_timer_stop(void);
bool scene_arch_hpet_init(const struct scene_boot_info *boot_info);
bool scene_arch_hpet_ready(void);
uint64_t scene_arch_hpet_counter(void);
uint64_t scene_arch_hpet_frequency_hz(void);
uint64_t scene_arch_timestamp_counter(void);
bool scene_arch_timestamp_counter_invariant(void);
uint64_t scene_arch_timestamp_counter_frequency_hz(void);
_Noreturn void scene_arch_halt_forever(void);

#endif
