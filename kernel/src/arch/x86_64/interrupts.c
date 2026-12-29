#include "apic.h"
#if defined(SCENEOS_RING3_SELF_TEST)
#include "ring3_test.h"
#endif
#include "../../core/local_timer_internal.h"
#include "../../core/thread_internal.h"
#include "../../core/process_internal.h"
#include "user.h"

#include <scene/abi.h>
#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/descriptors.h>
#include <scene/log.h>
#include <scene/process.h>
#include <scene/exceptions.h>
#include <scene/interrupts.h>
#include <scene/irq.h>

#include <stdint.h>

_Static_assert(offsetof(struct scene_interrupt_frame, vector) == 15U * sizeof(uint64_t),
    "interrupts.asm must match the saved register layout");
_Static_assert(sizeof(struct scene_interrupt_frame) == 22U * sizeof(uint64_t),
    "interrupts.asm must match the hardware interrupt frame");

#define SCENE_PIC_MASTER_COMMAND 0x20U
#define SCENE_PIC_MASTER_DATA 0x21U
#define SCENE_PIC_SLAVE_COMMAND 0xa0U
#define SCENE_PIC_SLAVE_DATA 0xa1U
#define SCENE_PIC_EOI 0x20U
#define SCENE_PIC_IRQ_BASE 32U
#define SCENE_PIC_IRQ_COUNT 16U

extern const uintptr_t scene_interrupt_stubs[SCENE_PIC_IRQ_COUNT];
extern void scene_apic_spurious_stub(void);
extern void scene_local_timer_stub(void);
extern void scene_tlb_stub(void);
extern void scene_work_stub(void);

static uint16_t interrupt_mask = UINT16_MAX;

/* Reserve 0x40..0x5f for PCI messages. See interrupts.asm. All destinations
 * are the BSP, as for legacy lines, with local interrupts off during changes. */
#define MESSAGE_BASE 64U
#define MESSAGE_COUNT 32U
extern const uintptr_t scene_message_stubs[MESSAGE_COUNT];

struct message_slot {
    scene_message_handler handler;
    void *context;
};
static struct message_slot messages[MESSAGE_COUNT];

bool scene_arch_message_attach(scene_message_handler handler, void *context,
        struct scene_arch_message *message) {
    if (!handler || !message || !scene_arch_apic_ready() || scene_cpu_current() != 0 ||
            scene_arch_local_apic_id() >= 255U) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    for (unsigned i = 0; i < MESSAGE_COUNT; ++i) {
        if (!messages[i].handler) {
            messages[i] = (struct message_slot){handler, context};
            message->address = UINT64_C(0xfee00000) | (scene_arch_local_apic_id() << 12);
            message->data = MESSAGE_BASE + i;
            scene_arch_interrupts_restore(state);
            return true;
        }
    }
    scene_arch_interrupts_restore(state);
    return false;
}

bool scene_arch_message_detach(scene_message_handler handler, void *context,
        const struct scene_arch_message *message) {
    if (!message || !handler || scene_cpu_current() != 0 ||
            message->data - MESSAGE_BASE >= MESSAGE_COUNT) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    struct message_slot *slot = &messages[message->data - MESSAGE_BASE];
    const bool same = slot->handler == handler && slot->context == context;
    if (same) {
        *slot = (struct message_slot){0};
    }
    scene_arch_interrupts_restore(state);
    return same;
}

static void write_port8(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static void io_wait(void) {
    write_port8(0x80U, 0);
}

static void write_masks(void) {
    write_port8(
        SCENE_PIC_MASTER_DATA,
        (uint8_t)(interrupt_mask & UINT8_MAX)
    );
    write_port8(
        SCENE_PIC_SLAVE_DATA,
        (uint8_t)(interrupt_mask >> 8U)
    );
}

static void remap_pic(void) {
    write_port8(SCENE_PIC_MASTER_COMMAND, 0x11U);
    io_wait();
    write_port8(SCENE_PIC_SLAVE_COMMAND, 0x11U);
    io_wait();
    write_port8(SCENE_PIC_MASTER_DATA, SCENE_PIC_IRQ_BASE);
    io_wait();
    write_port8(
        SCENE_PIC_SLAVE_DATA,
        SCENE_PIC_IRQ_BASE + 8U
    );
    io_wait();
    write_port8(SCENE_PIC_MASTER_DATA, 1U << 2U);
    io_wait();
    write_port8(SCENE_PIC_SLAVE_DATA, 2U);
    io_wait();
    write_port8(SCENE_PIC_MASTER_DATA, 0x01U);
    io_wait();
    write_port8(SCENE_PIC_SLAVE_DATA, 0x01U);
    io_wait();
    write_masks();
}

static void end_of_interrupt(uint8_t irq) {
    if (irq >= 8U) {
        write_port8(SCENE_PIC_SLAVE_COMMAND, SCENE_PIC_EOI);
    }
    write_port8(SCENE_PIC_MASTER_COMMAND, SCENE_PIC_EOI);
}

bool scene_arch_irq_enable(uint32_t irq) {
    if (irq == 2 || irq >= SCENE_PIC_IRQ_COUNT) {
        return false;
    }
    if (scene_arch_apic_ready()) {
        return scene_arch_apic_set_irq(
            (uint8_t)irq,
            (uint8_t)(SCENE_PIC_IRQ_BASE + irq),
            false
        );
    }
    interrupt_mask &= (uint16_t)~(UINT16_C(1) << irq);
    if (irq >= 8U) {
        interrupt_mask &= (uint16_t)~(UINT16_C(1) << 2U);
    }
    write_masks();
    return true;
}

bool scene_arch_irq_disable(uint32_t irq) {
    if (irq == 2 || irq >= SCENE_PIC_IRQ_COUNT) {
        return false;
    }
    if (scene_arch_apic_ready()) {
        return scene_arch_apic_set_irq(
            (uint8_t)irq,
            (uint8_t)(SCENE_PIC_IRQ_BASE + irq),
            true
        );
    }
    interrupt_mask |= (uint16_t)(UINT16_C(1) << irq);
    if (irq >= 8U && (interrupt_mask & UINT16_C(0xff00)) ==
        UINT16_C(0xff00)) {
        interrupt_mask |= UINT16_C(1) << 2U;
    }
    write_masks();
    return true;
}

void scene_arch_interrupts_init(void) {
    scene_arch_interrupts_disable();
    for (unsigned i = 0; i < MESSAGE_COUNT; ++i) {
        scene_arch_idt_set_gate((uint8_t)(MESSAGE_BASE + i), scene_message_stubs[i], 0);
    }
    scene_arch_idt_set_gate(SCENE_TLB_VECTOR, (uintptr_t)scene_tlb_stub, 0);
    scene_arch_idt_set_gate(SCENE_WORK_VECTOR, (uintptr_t)scene_work_stub, 0);
    for (uint8_t irq = 0; irq < SCENE_PIC_IRQ_COUNT; ++irq) {
        scene_arch_idt_set_gate(
            (uint8_t)(SCENE_PIC_IRQ_BASE + irq),
            scene_interrupt_stubs[irq],
            0
        );
    }
    scene_arch_idt_set_gate(
        SCENE_LOCAL_TIMER_VECTOR,
        (uintptr_t)scene_local_timer_stub,
        0
    );
    scene_arch_idt_set_gate(
        UINT8_MAX,
        (uintptr_t)scene_apic_spurious_stub,
        0
    );
    interrupt_mask = UINT16_MAX;
    remap_pic();
}

bool scene_arch_interrupts_activate_apic(
    const struct scene_boot_info *boot_info
) {
#if defined(SCENEOS_FORCE_PIC)
    (void)boot_info;
#else
    if (scene_arch_apic_init(boot_info)) {
        return true;
    }
#endif
    scene_arch_apic_disable_for_pic();
    return false;
}

const char *scene_arch_interrupt_controller(void) {
    return scene_arch_apic_ready() ? "Local APIC + IOAPIC" : "8259A PIC";
}

uint32_t scene_arch_local_apic_id(void) {
    return scene_arch_apic_id();
}

uint32_t scene_arch_timer_gsi(void) {
    return scene_arch_apic_timer_gsi();
}

void scene_arch_interrupts_enable(void) {
    __asm__ volatile ("sti" : : : "memory");
}

void scene_arch_interrupts_disable(void) {
    __asm__ volatile ("cli" : : : "memory");
}

uint64_t scene_arch_interrupts_save(void) {
    uint64_t state;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(state) : : "memory");
    return state;
}

void scene_arch_interrupts_restore(uint64_t state) {
    if ((state & (UINT64_C(1) << 9U)) != 0) {
        scene_arch_interrupts_enable();
    } else {
        scene_arch_interrupts_disable();
    }
}

bool scene_arch_interrupts_enabled(void) {
    uint64_t state;
    __asm__ volatile ("pushfq; popq %0" : "=r"(state) : : "memory");
    return (state & (UINT64_C(1) << 9U)) != 0;
}

void scene_arch_interrupt_dispatch(
    struct scene_interrupt_frame *frame
) {
    if (frame == 0) {
        return;
    }
#if defined(SCENEOS_RING3_SELF_TEST)
    if (frame->vector == SCENE_RING3_TEST_VECTOR || frame->vector == 14U) {
        scene_ring3_test_dispatch(frame);
        return;
    }
#endif
    const bool user = (frame->code_segment & 3U) == 3U;
    if (user && ((uintptr_t)(frame + 1) != scene_arch_kernel_stack_top() ||
        frame->code_segment != SCENE_USER_CS || frame->stack_segment != SCENE_USER_SS ||
        (frame->flags & 0x3200U) != 0x200U)) {
        scene_panic("Invalid hardware user frame");
    }
    if (frame->vector == SCENE_SYSCALL_VECTOR) {
        /* Scalar queries need no mutable process or device state and can
         * sample the actual execution CPU without first returning home. */
        if (user && scene_thread_user_affinity() &&
            (frame->rax == SCENE_SYS_CPU || frame->rax == SCENE_SYS_CLOCK_NS)) {
            if (frame->rax == SCENE_SYS_CLOCK_NS) {
                frame->rax = scene_clock_monotonic_ns();
            } else if (frame->rsi || frame->rdx || frame->r10 || frame->r8 || frame->r9) {
                frame->rax = (uint64_t)-SCENE_EINVAL;
            } else {
                switch (frame->rdi) {
                    case SCENE_CPU_CURRENT: frame->rax = scene_cpu_current(); break;
                    case SCENE_CPU_AVAILABLE: frame->rax = scene_thread_user_cpus(); break;
                    case SCENE_CPU_AFFINITY: frame->rax = scene_thread_user_affinity(); break;
                    default: frame->rax = (uint64_t)-SCENE_EINVAL; break;
                }
            }
        } else {
            if (scene_cpu_current() && !scene_syscall_local(frame->rax, frame->rdi)) {
                scene_thread_user_service();
            }
            if (!user) {
                scene_panic("System call outside a user process");
            }
            const bool allowed = scene_process_authorized(frame->rax, frame->rdi);
            scene_arch_interrupts_enable();
            frame->rax = allowed ? (uint64_t)scene_syscall(frame->rax, frame->rdi, frame->rsi,
                frame->rdx, frame->r10, frame->r8, frame->r9) : (uint64_t)-SCENE_EACCES;
            scene_arch_interrupts_disable();
            scene_thread_user_return();
        }
    } else if (frame->vector == SCENE_TLB_VECTOR) {
        scene_arch_poll_invalidation();
        scene_arch_apic_eoi();
    } else if (frame->vector == SCENE_WORK_VECTOR) {
        const size_t cpu = scene_cpu_current();
        scene_arch_apic_eoi();
        if (cpu == 0) {
            scene_thread_on_wait_ipi();
            scene_parallel_collect();
        } else {
            scene_parallel_tick(cpu, scene_arch_job_pending(cpu), false);
        }
    } else if (frame->vector - MESSAGE_BASE < MESSAGE_COUNT) {
        const struct message_slot *slot = &messages[frame->vector - MESSAGE_BASE];
        if (slot->handler) {
            slot->handler(slot->context);
        }
        scene_arch_apic_eoi();
    } else if (frame->vector == SCENE_LOCAL_TIMER_VECTOR) {
        const size_t cpu = scene_cpu_current();
        if (cpu) {
            scene_arch_apic_eoi();
            scene_parallel_tick(cpu, false, true);
        } else {
            const bool tick = scene_local_timer_on_interrupt();
            scene_arch_apic_eoi();
            scene_local_timer_after_eoi();
            if (tick && (frame->flags & (UINT64_C(1) << 9U)) != 0) {
                scene_thread_on_timer_return(user);
            }
        }
    } else if (frame->vector >= SCENE_PIC_IRQ_BASE &&
        frame->vector < SCENE_PIC_IRQ_BASE + SCENE_PIC_IRQ_COUNT) {
        const uint8_t irq = (uint8_t)(frame->vector - SCENE_PIC_IRQ_BASE);
        const bool handled = scene_irq_dispatch(irq);
        if (scene_arch_apic_ready()) {
            scene_arch_apic_eoi();
        } else {
            end_of_interrupt(irq);
        }
#if defined(SCENEOS_RING3_SELF_TEST)
        if (handled && irq == 0 && user && scene_process_current() == SCENE_KERNEL_PID) {
            scene_ring3_test_tick(frame);
        }
#endif
        if (handled && irq == 0) {
            scene_parallel_watchdog();
            scene_thread_on_wait_tick();
        }
        /* EOI before suspending either kind of frame on the worker stack. */
        if (handled && irq == 0 && (frame->flags & (UINT64_C(1) << 9U)) != 0 &&
            scene_local_timer_accept_pit()) {
            scene_thread_on_timer_return(user);
        }
    }
    if (user && (frame->stack_pointer >= SCENE_USER_LIMIT ||
        frame->instruction_pointer >= SCENE_USER_LIMIT)) {
        /* A user-controlled noncanonical RSP must never fault in kernel IRET. */
        scene_thread_user_service();
        scene_process_fault(13U, 0, frame->instruction_pointer);
    }
}
