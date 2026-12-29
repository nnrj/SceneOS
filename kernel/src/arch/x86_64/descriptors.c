#include "smp.h"

#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/cpu.h>
#include <scene/descriptors.h>

#include <stddef.h>
#include <stdint.h>

#define SCENE_RING0_STACK_SIZE (32U * 1024U)
#define SCENE_IST_STACK_SIZE (16U * 1024U)
#define SCENE_TSS_SELECTOR 0x18U

struct __attribute__((packed)) descriptor_table_pointer {
    uint16_t limit;
    uint64_t base;
};

struct __attribute__((packed)) task_state_segment {
    uint32_t reserved0;
    volatile uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist1;
    uint64_t ist2;
    uint64_t ist3;
    uint64_t ist4;
    uint64_t ist5;
    uint64_t ist6;
    uint64_t ist7;
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t io_map_base;
};

_Static_assert(sizeof(struct task_state_segment) == 104U, "invalid x86-64 TSS");
_Static_assert(offsetof(struct task_state_segment, rsp0) == 4U, "invalid TSS RSP0 offset");

struct cpu_descriptors {
    uint64_t gdt[7];
    struct task_state_segment tss;
    _Alignas(16) uint8_t ring0[SCENE_RING0_STACK_SIZE];
    _Alignas(16) uint8_t ist[4][SCENE_IST_STACK_SIZE];
};

static struct cpu_descriptors cpus[SCENE_BOOT_MAX_CPUS];
static _Alignas(16) uint8_t ap_stacks[SCENE_BOOT_MAX_CPUS - 1U][SCENE_RING0_STACK_SIZE];

extern void scene_arch_load_gdt(
    const struct descriptor_table_pointer *pointer,
    uint16_t tss_selector
);

static uint64_t stack_top(uint8_t *stack, size_t size) {
    return (uint64_t)(uintptr_t)(stack + size);
}

static void install_tss_descriptor(struct cpu_descriptors *cpu) {
    const uint64_t base = (uint64_t)(uintptr_t)&cpu->tss;
    const uint64_t limit = sizeof(cpu->tss) - 1U;
    cpu->gdt[3] =
        (limit & UINT64_C(0xffff)) |
        ((base & UINT64_C(0xffff)) << 16U) |
        (((base >> 16U) & UINT64_C(0xff)) << 32U) |
        (UINT64_C(0x89) << 40U) |
        (((limit >> 16U) & UINT64_C(0x0f)) << 48U) |
        (((base >> 24U) & UINT64_C(0xff)) << 56U);
    cpu->gdt[4] = base >> 32U;
}

void scene_arch_select_kernel_stack(uintptr_t top) {
    struct cpu_descriptors *cpu = &cpus[scene_cpu_current()];
    cpu->tss.rsp0 = top != 0 ? top : stack_top(cpu->ring0, sizeof(cpu->ring0));
}

uintptr_t scene_arch_kernel_stack_top(void) {
    /* A preemption between the APIC ID read and the TSS access could
     * resume this same continuation on another CPU. */
    const uint64_t flags = scene_arch_interrupts_save();
    const uintptr_t top = cpus[scene_cpu_current()].tss.rsp0;
    scene_arch_interrupts_restore(flags);
    return top;
}

static void install(struct cpu_descriptors *cpu) {
    cpu->gdt[0] = 0;
    cpu->gdt[1] = UINT64_C(0x00af9b000000ffff);
    cpu->gdt[2] = UINT64_C(0x00cf93000000ffff);
    /* User data (0x2b) and 64-bit code (0x33) follow the two TSS slots. */
    cpu->gdt[5] = UINT64_C(0x00cff3000000ffff);
    cpu->gdt[6] = UINT64_C(0x00affb000000ffff);

    cpu->tss.rsp0 = stack_top(cpu->ring0, sizeof(cpu->ring0));
    cpu->tss.ist1 = stack_top(cpu->ist[0], SCENE_IST_STACK_SIZE);
    cpu->tss.ist2 = stack_top(cpu->ist[1], SCENE_IST_STACK_SIZE);
    cpu->tss.ist3 = stack_top(cpu->ist[2], SCENE_IST_STACK_SIZE);
    cpu->tss.ist4 = stack_top(cpu->ist[3], SCENE_IST_STACK_SIZE);
    cpu->tss.io_map_base = (uint16_t)sizeof(cpu->tss);
    install_tss_descriptor(cpu);

    const struct descriptor_table_pointer pointer = {
        .limit = (uint16_t)(sizeof(cpu->gdt) - 1U),
        .base = (uint64_t)(uintptr_t)cpu->gdt
    };
    scene_arch_load_gdt(&pointer, SCENE_TSS_SELECTOR);
}

void scene_arch_descriptors_init(void) {
    install(&cpus[0]);
}

uintptr_t scene_secondary_stack(size_t index) {
    return stack_top(ap_stacks[index - 1U], SCENE_RING0_STACK_SIZE);
}

void scene_secondary_descriptors(size_t index) {
    install(&cpus[index]);
}

uint8_t scene_arch_ist_index(uintptr_t stack_address) {
    const struct cpu_descriptors *cpu = &cpus[scene_cpu_current()];
    for (size_t index = 0; index < 4U; ++index) {
        const uintptr_t base = (uintptr_t)cpu->ist[index];
        if (stack_address >= base && stack_address - base < SCENE_IST_STACK_SIZE) {
            return (uint8_t)(index + 1U);
        }
    }
    return 0;
}
