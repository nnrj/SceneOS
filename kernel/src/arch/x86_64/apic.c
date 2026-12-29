#include "acpi.h"
#include "apic.h"
#include "cpuid.h"
#include "madt.h"

#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SCENE_LOCAL_APIC_VIRTUAL UINT64_C(0xffffe00000000000)
#define SCENE_IO_APIC_VIRTUAL UINT64_C(0xffffe00000010000)
#define SCENE_IA32_APIC_BASE_MSR 0x1bU
#define SCENE_IA32_APIC_X2_ENABLE (UINT64_C(1) << 10U)
#define SCENE_IA32_APIC_ENABLE (UINT64_C(1) << 11U)
#define SCENE_IA32_APIC_ADDRESS_MASK UINT64_C(0x0000000ffffff000)
#define SCENE_LOCAL_APIC_ID 0x020U
#define SCENE_LOCAL_APIC_TPR 0x080U
#define SCENE_LOCAL_APIC_EOI 0x0b0U
#define SCENE_LOCAL_APIC_SPURIOUS 0x0f0U
#define SCENE_LOCAL_APIC_CMCI 0x2f0U
#define SCENE_LOCAL_APIC_ICR_LOW 0x300U
#define SCENE_LOCAL_APIC_ICR_HIGH 0x310U
#define SCENE_LOCAL_APIC_TIMER 0x320U
#define SCENE_LOCAL_APIC_THERMAL 0x330U
#define SCENE_LOCAL_APIC_PERFORMANCE 0x340U
#define SCENE_LOCAL_APIC_LINT0 0x350U
#define SCENE_LOCAL_APIC_LINT1 0x360U
#define SCENE_LOCAL_APIC_ERROR 0x370U
#define SCENE_LOCAL_APIC_INITIAL_COUNT 0x380U
#define SCENE_LOCAL_APIC_CURRENT_COUNT 0x390U
#define SCENE_LOCAL_APIC_DIVIDE 0x3e0U
#define SCENE_LOCAL_APIC_ISR 0x100U
#define SCENE_LOCAL_APIC_IRR 0x200U
#define SCENE_LOCAL_APIC_DIVIDE_16 0x03U
#define SCENE_LOCAL_APIC_PERIODIC (1U << 17U)
#define SCENE_LOCAL_APIC_SEND_PENDING (1U << 12U)
#define SCENE_LOCAL_APIC_MASKED (1U << 16U)
#define SCENE_IO_APIC_VERSION 0x01U
#define SCENE_IO_APIC_REDIRECTION_BASE 0x10U

static struct madt_topology topology;
static volatile uint32_t *local_apic;
static uint32_t bootstrap_apic_id;
static bool apic_ready;

static uint64_t read_msr(uint32_t index) {
    uint32_t low;
    uint32_t high;
    __asm__ volatile (
        "rdmsr"
        : "=a"(low), "=d"(high)
        : "c"(index)
    );
    return ((uint64_t)high << 32U) | low;
}

static void write_msr(uint32_t index, uint64_t value) {
    __asm__ volatile (
        "wrmsr"
        :
        : "c"(index),
          "a"((uint32_t)value),
          "d"((uint32_t)(value >> 32U))
        : "memory"
    );
}

static bool processor_has_apic(void) {
    uint32_t eax = 1U;
    uint32_t ebx;
    uint32_t ecx;
    uint32_t edx;
    __asm__ volatile (
        "cpuid"
        : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
    );
    (void)ebx;
    (void)ecx;
    return (edx & (1U << 9U)) != 0;
}

static uint32_t local_read(uint32_t offset) {
    return local_apic[offset / sizeof(uint32_t)];
}

static void local_write(uint32_t offset, uint32_t value) {
    local_apic[offset / sizeof(uint32_t)] = value;
    (void)local_read(SCENE_LOCAL_APIC_ID);
}

static uint64_t io_address(size_t index) {
    return SCENE_IO_APIC_VIRTUAL + index * SCENE_PAGE_SIZE;
}

static uint32_t io_read(size_t index, uint8_t reg) {
    volatile uint32_t *io = (void *)(uintptr_t)io_address(index);
    io[0] = reg;
    return io[4];
}

static void io_write(size_t index, uint8_t reg, uint32_t value) {
    volatile uint32_t *io = (void *)(uintptr_t)io_address(index);
    io[0] = reg;
    io[4] = value;
}

static bool map_controllers(const struct scene_boot_info *boot) {
    const uint64_t flags = SCENE_PAGE_WRITABLE | SCENE_PAGE_DEVICE;
    if (!scene_boot_device_span(boot, topology.local, SCENE_PAGE_SIZE) ||
            !scene_paging_map(SCENE_LOCAL_APIC_VIRTUAL, topology.local, flags)) {
        return false;
    }
    size_t mapped = 0;
    while (mapped < topology.io_count) {
        struct madt_io *controller = &topology.io[mapped];
        if (!scene_boot_device_span(boot, controller->address, SCENE_PAGE_SIZE) ||
                !scene_paging_map(io_address(mapped), controller->address, flags)) {
            break;
        }
        const uint32_t version = io_read(mapped++, SCENE_IO_APIC_VERSION);
        const unsigned pins = ((version >> 16) & 255U) + 1U;
        if (!(version & 255U) || (version & 255U) == 255U || pins > 120U) {
            break;
        }
        controller->pins = (uint8_t)pins;
    }
    bool valid = mapped == topology.io_count && madt_check_pins(&topology);
    /* Ensure all supported ISA sources can be routed before enabling any
     * controllers. Validate override targets independently of table order. */
    for (unsigned i = 0; valid && i < SCENE_IRQ_LINE_COUNT; ++i) {
        size_t controller;
        uint8_t pin;
        if (topology.legacy[i].overridden || i == 0 || i == 1 || i == 4 || i == 12 || i == 15) {
            valid = madt_route_irq(&topology, i, &controller, &pin);
        }
    }
    if (valid) {
        return true;
    }
    while (mapped) {
        (void)scene_paging_unmap(io_address(--mapped), 0);
    }
    (void)scene_paging_unmap(SCENE_LOCAL_APIC_VIRTUAL, 0);
    return false;
}

bool scene_arch_apic_reserved(uint64_t base, uint64_t end) {
    if (!apic_ready) {
        return false;
    }
    if (topology.local < end && base < topology.local + SCENE_PAGE_SIZE) {
        return true;
    }
    for (size_t i = 0; i < topology.io_count; ++i) {
        const uint64_t first = topology.io[i].address;
        if (first < end && base < first + SCENE_PAGE_SIZE) {
            return true;
        }
    }
    return false;
}

bool scene_arch_apic_uid(uint32_t id, uint32_t *uid) {
    const struct madt_cpu *cpu = madt_find_cpu(&topology, id);
    if (!apic_ready || !cpu || !cpu->enabled || !uid || id >= UINT8_MAX) {
        return false;
    }
    *uid = cpu->uid;
    return true;
}

static void enable_local(void) {
    local_write(SCENE_LOCAL_APIC_TIMER,
        SCENE_LOCAL_APIC_MASKED | SCENE_LOCAL_TIMER_VECTOR);
    local_write(SCENE_LOCAL_APIC_INITIAL_COUNT, 0);
    local_write(SCENE_LOCAL_APIC_CMCI, SCENE_LOCAL_APIC_MASKED);
    local_write(SCENE_LOCAL_APIC_THERMAL, SCENE_LOCAL_APIC_MASKED);
    local_write(SCENE_LOCAL_APIC_PERFORMANCE, SCENE_LOCAL_APIC_MASKED);
    local_write(SCENE_LOCAL_APIC_LINT0, SCENE_LOCAL_APIC_MASKED);
    local_write(SCENE_LOCAL_APIC_LINT1, SCENE_LOCAL_APIC_MASKED);
    local_write(SCENE_LOCAL_APIC_ERROR, SCENE_LOCAL_APIC_MASKED);
    local_write(SCENE_LOCAL_APIC_TPR, 0);
    local_write(SCENE_LOCAL_APIC_SPURIOUS, 0x100U | 0xffU);
}

uint32_t scene_arch_apic_current(void) {
    return local_read(SCENE_LOCAL_APIC_ID) >> 24U;
}

bool scene_arch_apic_secondary(uint32_t id) {
    const uint64_t base = read_msr(SCENE_IA32_APIC_BASE_MSR);
    if ((base & (SCENE_IA32_APIC_X2_ENABLE | SCENE_IA32_APIC_ENABLE)) !=
            SCENE_IA32_APIC_ENABLE || (base & SCENE_IA32_APIC_ADDRESS_MASK) != topology.local ||
            scene_arch_apic_current() != id) {
        return false;
    }
    enable_local();
    return true;
}

void scene_arch_apic_send(uint32_t target, uint8_t vector) {
    const uint64_t flags = scene_arch_interrupts_save();
    for (size_t i = 0; i < 1000000U; ++i) {
        if ((local_read(SCENE_LOCAL_APIC_ICR_LOW) & SCENE_LOCAL_APIC_SEND_PENDING) == 0) {
            local_write(SCENE_LOCAL_APIC_ICR_HIGH, target << 24U);
            local_write(SCENE_LOCAL_APIC_ICR_LOW, (1U << 14U) | vector);
            scene_arch_interrupts_restore(flags);
            return;
        }
        __asm__ volatile ("pause");
    }
    scene_panic("IPI delivery stalled");
}

bool scene_arch_apic_init(const struct scene_boot_info *boot_info) {
    if (!processor_has_apic() ||
            !madt_parse(scene_acpi_find_table(boot_info, "APIC"), &topology) ||
            (topology.local & ~SCENE_IA32_APIC_ADDRESS_MASK) != 0) {
        return false;
    }
    const uint64_t base = read_msr(SCENE_IA32_APIC_BASE_MSR);
    const uint32_t bsp = read_cpuid(1).ebx >> 24;
    const struct madt_cpu *cpu = madt_find_cpu(&topology, bsp);
    if (!cpu || !cpu->enabled || bsp == UINT8_MAX || (base & SCENE_IA32_APIC_X2_ENABLE) ||
            (base & SCENE_IA32_APIC_ADDRESS_MASK) != topology.local || !map_controllers(boot_info)) {
        return false;
    }
    local_apic = (volatile uint32_t *)(uintptr_t)SCENE_LOCAL_APIC_VIRTUAL;
    if (!(base & SCENE_IA32_APIC_ENABLE)) {
        write_msr(SCENE_IA32_APIC_BASE_MSR, base | SCENE_IA32_APIC_ENABLE);
    }
    bootstrap_apic_id = scene_arch_apic_current();
    if (bootstrap_apic_id != bsp) {
        scene_panic("Local APIC identity differs from CPUID");
    }
    enable_local();
    for (size_t i = 0; i < topology.io_count; ++i) {
        for (unsigned pin = 0; pin < topology.io[i].pins; ++pin) {
            const uint8_t reg = (uint8_t)(SCENE_IO_APIC_REDIRECTION_BASE + pin * 2U);
            io_write(i, reg, 1U << 16U);
            io_write(i, (uint8_t)(reg + 1U), 0);
        }
    }
    apic_ready = true;
    size_t enabled = 0;
    for (size_t i = 0; i < topology.cpu_count; ++i) {
        enabled += topology.cpus[i].enabled;
    }
    scene_log_u64("MADT processors: ", topology.cpu_count);
    scene_log_u64("MADT enabled processors: ", enabled);
    scene_log_u64("MADT IOAPICs: ", topology.io_count);
    return true;
}

bool scene_arch_apic_set_irq(uint8_t irq, uint8_t vector, bool masked) {
    size_t index;
    uint8_t pin;
    if (!apic_ready || !madt_route_irq(&topology, irq, &index, &pin)) {
        return false;
    }
    const uint16_t flags = topology.legacy[irq].flags;
    uint32_t low = vector;
    if ((flags & 3U) == 3U) {
        low |= 1U << 13U;
    }
    if (((flags >> 2U) & 3U) == 3U) {
        low |= 1U << 15U;
    }
    const uint8_t reg = (uint8_t)(SCENE_IO_APIC_REDIRECTION_BASE + pin * 2U);
    io_write(index, reg, low | (1U << 16U));
    io_write(index, (uint8_t)(reg + 1U), bootstrap_apic_id << 24U);
    if (!masked) {
        io_write(index, reg, low);
    }
    return true;
}

void scene_arch_apic_disable_for_pic(void) {
    /* Firmware may leave the APIC enabled with the PIC's LINT0 path masked.
     * Global disable lets the BSP accept legacy 8259A interrupts directly.
     * This is a boot-time fallback, before any SceneOS IRQ is enabled. */
    if (processor_has_apic()) {
        const uint64_t apic_base = read_msr(SCENE_IA32_APIC_BASE_MSR);
        write_msr(SCENE_IA32_APIC_BASE_MSR, apic_base & ~(
            SCENE_IA32_APIC_ENABLE | SCENE_IA32_APIC_X2_ENABLE
        ));
    }
    apic_ready = false;
}

void scene_arch_apic_eoi(void) {
    if (apic_ready) {
        local_write(SCENE_LOCAL_APIC_EOI, 0);
    }
}

bool scene_arch_apic_ready(void) {
    return apic_ready;
}

uint32_t scene_arch_apic_id(void) {
    return bootstrap_apic_id;
}

uint32_t scene_arch_apic_timer_gsi(void) {
    return apic_ready ? topology.legacy[0].gsi : 0;
}

bool scene_arch_local_timer_available(void) {
    return apic_ready;
}

bool scene_arch_local_timer_pending(void) {
    if (!apic_ready) {
        return false;
    }
    const uint32_t bank = (SCENE_LOCAL_TIMER_VECTOR / 32U) * 16U;
    const uint32_t bit = UINT32_C(1) << (SCENE_LOCAL_TIMER_VECTOR % 32U);
    return ((local_read(SCENE_LOCAL_APIC_IRR + bank) |
        local_read(SCENE_LOCAL_APIC_ISR + bank)) & bit) != 0 ||
        (local_read(SCENE_LOCAL_APIC_TIMER) &
            SCENE_LOCAL_APIC_SEND_PENDING) != 0;
}

void scene_arch_local_timer_stop(void) {
    if (apic_ready) {
        local_write(SCENE_LOCAL_APIC_TIMER,
            SCENE_LOCAL_TIMER_VECTOR | SCENE_LOCAL_APIC_MASKED);
        local_write(SCENE_LOCAL_APIC_INITIAL_COUNT, 0);
    }
}

bool scene_arch_local_timer_configure(
    uint32_t initial_count, bool periodic, bool masked
) {
    if (!apic_ready || initial_count == 0 ||
        scene_arch_local_timer_pending()) {
        return false;
    }
    scene_arch_local_timer_stop();
    local_write(SCENE_LOCAL_APIC_DIVIDE, SCENE_LOCAL_APIC_DIVIDE_16);
    uint32_t control = SCENE_LOCAL_TIMER_VECTOR;
    if (periodic) {
        control |= SCENE_LOCAL_APIC_PERIODIC;
    }
    if (masked) {
        control |= SCENE_LOCAL_APIC_MASKED;
    }
    local_write(SCENE_LOCAL_APIC_TIMER, control);
    /* Initial count is written last; it is what starts the countdown. */
    local_write(SCENE_LOCAL_APIC_INITIAL_COUNT, initial_count);
    return true;
}

uint32_t scene_arch_local_timer_current_count(void) {
    return apic_ready ? local_read(SCENE_LOCAL_APIC_CURRENT_COUNT) : 0;
}
