#ifndef SCENE_X86_64_APIC_H
#define SCENE_X86_64_APIC_H

#include <stdbool.h>
#include <stdint.h>

/* Keep the timer stub's pushed vector in interrupts.asm in sync. */
#define SCENE_LOCAL_TIMER_VECTOR 48U
#define SCENE_TLB_VECTOR 49U
#define SCENE_WORK_VECTOR 50U

struct scene_boot_info;

bool scene_arch_apic_init(const struct scene_boot_info *boot_info);
void scene_arch_apic_disable_for_pic(void);
bool scene_arch_apic_set_irq(uint8_t irq, uint8_t vector, bool masked);
void scene_arch_apic_eoi(void);
bool scene_arch_apic_ready(void);
bool scene_arch_apic_reserved(uint64_t base, uint64_t end);
bool scene_arch_apic_uid(uint32_t id, uint32_t *uid);
bool scene_arch_apic_secondary(uint32_t id);
uint32_t scene_arch_apic_current(void);
void scene_arch_apic_send(uint32_t target, uint8_t vector);
uint32_t scene_arch_apic_id(void);
uint32_t scene_arch_apic_timer_gsi(void);

#endif
