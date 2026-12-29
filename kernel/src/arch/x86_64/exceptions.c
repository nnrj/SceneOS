#include <scene/arch.h>
#include <scene/descriptors.h>
#include <scene/exceptions.h>
#include <scene/log.h>
#include <scene/process.h>
#include "../../core/process_internal.h"
#include "../../core/thread_internal.h"
#include "user.h"
#if defined(SCENEOS_RING3_SELF_TEST)
#include "ring3_test.h"
#endif

#include <stddef.h>
#include <stdint.h>

struct __attribute__((packed)) idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t attributes;
    uint16_t offset_middle;
    uint32_t offset_high;
    uint32_t reserved;
};

struct __attribute__((packed)) descriptor_table_pointer {
    uint16_t limit;
    uint64_t base;
};

static struct idt_entry interrupt_descriptor_table[256];

extern const uintptr_t scene_exception_stubs[32];
extern void scene_syscall_stub(void);
extern void scene_arch_load_idt(
    const struct descriptor_table_pointer *pointer
);

void scene_arch_idt_set_gate(
    uint8_t vector,
    uintptr_t handler,
    uint8_t ist
) {
    interrupt_descriptor_table[vector] = (struct idt_entry){
        .offset_low = (uint16_t)(handler & UINT16_MAX),
        .selector = 0x08,
        .ist = (uint8_t)(ist & 0x07U),
        .attributes = 0x8e,
        .offset_middle = (uint16_t)((handler >> 16U) & UINT16_MAX),
        .offset_high = (uint32_t)(handler >> 32U),
        .reserved = 0
    };
}

#if defined(SCENEOS_RING3_SELF_TEST)
/* Only the focused kernel can install this single DPL 3 interrupt gate.
 * Bootstrap changes it with IF clear and no concurrent user execution. */
extern void scene_ring3_test_stub(void);
volatile uint8_t scene_ring3_gate_active;

void scene_ring3_test_gate(bool enabled) {
    scene_ring3_gate_active = enabled ? 1U : 0U;
    if (enabled) {
        scene_arch_idt_set_gate(SCENE_RING3_TEST_VECTOR, (uintptr_t)scene_ring3_test_stub, 0);
        interrupt_descriptor_table[SCENE_RING3_TEST_VECTOR].attributes = 0xee;
    } else {
        interrupt_descriptor_table[SCENE_RING3_TEST_VECTOR] = (struct idt_entry){0};
    }
}
#endif

void scene_arch_exceptions_init(void) {
    for (uint8_t vector = 0; vector < 32U; ++vector) {
        uint8_t ist = 0;
        if (vector == 8U) {
            ist = 1;
        } else if (vector == 2U) {
            ist = 2;
        } else if (vector == 18U) {
            ist = 3;
        }
#if defined(SCENEOS_EXCEPTION_SELF_TEST)
        else if (vector == 3U) {
            ist = 4;
        }
#endif
        scene_arch_idt_set_gate(
            vector,
            scene_exception_stubs[vector],
            ist
        );
    }

    scene_arch_idt_set_gate(SCENE_SYSCALL_VECTOR, (uintptr_t)scene_syscall_stub, 0);
    interrupt_descriptor_table[SCENE_SYSCALL_VECTOR].attributes = 0xee;
    scene_arch_idt_load();
}

void scene_arch_idt_load(void) {
    const struct descriptor_table_pointer pointer = {
        .limit = (uint16_t)(sizeof(interrupt_descriptor_table) - 1U),
        .base = (uint64_t)(uintptr_t)interrupt_descriptor_table
    };
    scene_arch_load_idt(&pointer);
}

_Noreturn void scene_arch_exception_dispatch(
    const struct scene_exception_frame *frame
) {
    /* NMI, double fault, machine check and faults inside the kernel keep
     * their fatal diagnostics. Never abandon an IST stack as a worker. */
    if (frame != 0 && frame->code_segment == SCENE_USER_CS &&
        (uintptr_t)(frame + 1) + 2U * sizeof(uint64_t) == scene_arch_kernel_stack_top() &&
        frame->vector != 2U && frame->vector != 8U && frame->vector != 18U &&
        scene_thread_user_affinity()) {
        uintptr_t address = frame->instruction_pointer;
        if (frame->vector == 14U) {
            __asm__ volatile ("mov %%cr2, %0" : "=r"(address));
        }
        /* CR2 is local to the faulting processor. Read it before migrating
         * the suspended exception frame back to the process service CPU. */
        scene_thread_user_service();
        scene_process_fault((uint32_t)frame->vector, frame->error_code, address);
    }
    scene_log_line("");
    scene_log_line("[EXCEPTION] processor exception");
    if (frame != 0) {
        scene_log_u64("Vector: ", frame->vector);
        scene_log_hex("Error code: ", frame->error_code);
        scene_log_hex("Instruction pointer: ", frame->instruction_pointer);
        scene_log_hex("Flags: ", frame->flags);
        scene_log_u64(
            "IST index: ",
            scene_arch_ist_index((uintptr_t)frame)
        );
        if (frame->vector == 14U) {
            uint64_t fault_address;
            __asm__ volatile ("mov %%cr2, %0" : "=r"(fault_address));
            scene_log_hex("Fault address: ", fault_address);
            scene_log_line(
                (frame->error_code & 1U) != 0
                    ? "Page fault cause: protection violation"
                    : "Page fault cause: non-present page"
            );
            scene_log_line(
                (frame->error_code & 2U) != 0
                    ? "Page fault access: write"
                    : "Page fault access: read"
            );
            scene_log_line(
                (frame->error_code & 4U) != 0
                    ? "Page fault privilege: user"
                    : "Page fault privilege: supervisor"
            );
        }
    }
    scene_arch_halt_forever();
}
