/* Exercise the same objects used at boot with controlled firmware bytes
 * and observable architecture callbacks. The final boot uses real devices. */
#include "madt.h"
#include <scene/arch.h>
#include <scene/memory.h>

_Static_assert(sizeof(struct madt_topology) == 3416, "MADT topology layout");
_Static_assert(sizeof(struct scene_arch_context) == 560, "aligned CPU context");

static struct madt_topology topology;

static int check_madt(void) {
    /* LAPIC, offline CPU, x2APIC, two IOAPICs, PIT and mouse overrides,
     * a relocated LAPIC above 4 GiB, and a well-formed unknown record. */
    uint8_t entries[91] = {
        0, 8, 18, 4, 1, 0, 0, 0,
        0, 8, 19, 6, 2, 0, 0, 0,
        9, 16, 0, 0, 8, 1, 0, 0, 1, 0, 0, 0, 36, 1, 0, 0,
        1, 12, 11, 0, 0, 0x10, 0xc0, 0xfe, 32, 0, 0, 0,
        1, 12, 10, 0, 0, 0, 0xc0, 0xfe, 0, 0, 0, 0,
        2, 10, 0, 0, 2, 0, 0, 0, 0, 0,
        2, 10, 0, 12, 36, 0, 0, 0, 15, 0,
        5, 12, 0, 0, 0, 0, 0xe0, 0xfe, 1, 0, 0, 0,
        0xfe, 3, 0
    };
    uint8_t buffer[136] = {0};
    uint8_t *data = buffer + 1;
    memcpy(data, "APIC", 4);
    data[4] = 135;
    data[38] = 0xe0;
    data[39] = 0xfe;
    memcpy(data + 44, entries, sizeof(entries));
    const struct scene_acpi_sdt_header *table = (const void *)data;
    if (!madt_parse(table, &topology) || topology.cpu_count != 3 || topology.io_count != 2 ||
        topology.local != UINT64_C(0x1fee00000) || madt_check_pins(&topology)) return 31;
    const struct madt_cpu *a = madt_find_cpu(&topology, 4), *b = madt_find_cpu(&topology, 6);
    const struct madt_cpu *c = madt_find_cpu(&topology, 264);
    if (!a || a->uid != 18 || !a->enabled || !b || b->enabled || !b->online_capable ||
        !c || c->uid != 292 || madt_find_cpu(&topology, 36)) return 32;
    topology.io[0].pins = 24;
    topology.io[1].pins = 24;
    size_t controller;
    uint8_t pin;
    if (!madt_check_pins(&topology) ||
        !madt_route_irq(&topology, 0, &controller, &pin) || pin != 2 || controller != 1 ||
        madt_route_irq(&topology, 2, &controller, &pin) ||
        !madt_route_irq(&topology, 12, &controller, &pin) || pin != 4 || controller != 0 ||
        topology.legacy[12].flags != 15 || madt_locate(&topology, 24, &controller, &pin) ||
        !madt_locate(&topology, 55, &controller, &pin) || pin != 23 || controller ||
        madt_locate(&topology, 56, &controller, &pin)) return 33;
    topology.io[1].pins = 33;
    if (madt_check_pins(&topology)) return 34;
    topology.io[1].pins = 24;
    topology.io[0].base = UINT32_MAX - 22;
    if (madt_check_pins(&topology)) return 35;
    /* Corrupt one length, identity, GSI, flag or address at a time. */
    uint8_t at[15] = {89, 89, 45, 34, 37, 40, 68, 69, 74, 74, 70, 11, 10, 4, 80};
    uint8_t bad[15] = {0, 4, 11, 10, 0, 0, 1, 0, 2, 8, 2, 4, 18, 3, 1};
    for (size_t i = 0; i < sizeof(at); i++) {
        data[44 + at[i]] = bad[i];
        if (madt_parse(table, &topology)) return 36;
        data[44 + at[i]] = entries[at[i]];
    }
    data[4] -= 2;
    if (madt_parse(table, &topology)) return 37;
    data[4] = 135;
    if (!madt_parse(table, &topology) || topology.io[0].pins || topology.legacy[1].overridden ||
        topology.legacy[1].gsi != 1 || topology.io[0].base != 32) return 38;
    return 0;
}

static bool masked;
static bool failed;
static uint32_t line;
static unsigned calls;

uint64_t scene_arch_interrupts_save(void) {
    uint64_t old = masked;
    masked = true;
    return old;
}

void scene_arch_interrupts_restore(uint64_t state) {
    if (!masked) failed = true;
    masked = state != 0;
}

bool scene_arch_irq_enable(uint32_t irq) {
    if (!masked) failed = true;
    return irq == line;
}

bool scene_arch_irq_disable(uint32_t irq) {
    if (!masked) failed = true;
    return irq == line;
}

static void handler(uint32_t irq, void *context) {
    if (!masked || irq != 12 || context != &calls) failed = true;
    ++calls;
}

static int check_irq(void) {
    if (scene_irq_registered_count() || scene_irq_attach(12, handler, &calls) ||
        scene_irq_dispatch(12) || scene_irq_registered_count()) return 39;
    line = 12;
    if (!scene_irq_attach(12, handler, &calls) || scene_irq_attach(12, handler, &calls) ||
        scene_irq_registered_count() != 1 || scene_irq_detach(12, handler, 0) ||
        !scene_irq_dispatch(12) || calls != 1 || masked || failed) return 40;
    line = 1;
    if (scene_irq_detach(12, handler, &calls) || !scene_irq_dispatch(12) || calls != 2) return 41;
    line = 12;
    masked = true;
    if (!scene_irq_detach(12, handler, &calls) || scene_irq_dispatch(12) ||
        scene_irq_registered_count() || calls != 2 || !masked || failed) return 42;
    return 0;
}

struct pair {
    int a, b;
};
struct aligned_pair {
    char head;
    _Alignas(16) struct pair pair;
    uint32_t values[2];
};
static int8_t pad;
static struct aligned_pair aligned_global;

static int check_codegen(void) {
    struct aligned_pair local = {.pair = {2, 5}, .values = {7}};
    if (sizeof(local) != 32 || (uintptr_t)&local % 16 || (uintptr_t)&aligned_global.pair % 16 ||
        local.head || local.values[1]) return 43;
    pad = 1;
    struct pair copy = local.pair;
    local.pair = (struct pair){.a = local.pair.b, .b = local.pair.a};
    aligned_global = local;
    if (aligned_global.pair.a != 5 || aligned_global.pair.b != 2 ||
        aligned_global.values[0] != 7 || copy.a != 2 || pad != 1) return 44;
    int hits = 0;
    for (int i = -1; i < 4;) {
        switch (i++) {
            default: hits += 4; break;
            case -1: continue;
            case 0: hits += 7; /* fall through */
            case 1:
                switch (i) {
                    case 1: hits += 9; break;
                    default: hits += 8;
                }
                break;
            case 2: break;
        }
        ++hits;
    }
    if (hits != 32) return 45;
    return 0;
}

int puts(const char *text);

int main(void) {
    int error = check_codegen();
    if (!error) error = check_madt();
    if (!error) error = check_irq();
    if (error) return error;
    puts("MADT routes, IRQ callbacks and interrupt state verified");
    return 0;
}
