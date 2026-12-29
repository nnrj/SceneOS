#include "../arch/x86_64/madt.h"
#include "smp.h"

struct __attribute__((packed)) fixture {
    struct scene_acpi_sdt_header header;
    uint32_t local, flags;
    uint8_t active[8], offline[8], extended[16], high[12], low[12], pit[10], mouse[10];
    uint8_t relocation[12], unknown[3];
};

bool scene_test_madt(void) {
    static struct madt_topology topology;
    struct fixture data = {
        .header = {.signature = {'A', 'P', 'I', 'C'}, .length = sizeof(struct fixture)},
        .local = 0xfee00000U,
        .active = {0, 8, 18, 4, 1},
        .offline = {0, 8, 19, 6, 2},
        .extended = {9, 16, 0, 0, 8, 1, 0, 0, 1, 0, 0, 0, 36, 1},
        .high = {1, 12, 11, 0, 0, 0x10, 0xc0, 0xfe, 32},
        .low = {1, 12, 10, 0, 0, 0, 0xc0, 0xfe, 0},
        .pit = {2, 10, 0, 0, 2},
        .mouse = {2, 10, 0, 12, 36, 0, 0, 0, 15},
        .relocation = {5, 12, 0, 0, 0, 0, 0xe0, 0xfe, 1},
        .unknown = {0xfe, 3, 0}
    };
    if (!madt_parse(&data.header, &topology) || topology.io_count != 2 ||
            topology.cpu_count != 3 || topology.local != UINT64_C(0x1fee00000)) {
        return false;
    }
    const struct madt_cpu *cpu = madt_find_cpu(&topology, 4);
    const struct madt_cpu *spare = madt_find_cpu(&topology, 6);
    const struct madt_cpu *extended = madt_find_cpu(&topology, 264);
    if (!cpu || !cpu->enabled || cpu->uid != 18 || !spare || spare->enabled ||
            !spare->online_capable || !extended || extended->uid != 292 ||
            madt_find_cpu(&topology, 7) || madt_check_pins(&topology)) {
        return false;
    }
    topology.io[0].pins = 24;
    topology.io[1].pins = 24;
    size_t index;
    uint8_t pin;
    if (!madt_check_pins(&topology) ||
            !madt_route_irq(&topology, 0, &index, &pin) || index != 1 || pin != 2 ||
            madt_route_irq(&topology, 2, &index, &pin) ||
            !madt_route_irq(&topology, 12, &index, &pin) || index != 0 || pin != 4 ||
            topology.legacy[12].flags != 15 || madt_locate(&topology, 24, &index, &pin) ||
            madt_locate(&topology, 56, &index, &pin) ||
            !madt_locate(&topology, 55, &index, &pin) || index != 0 || pin != 23) {
        return false;
    }
    topology.io[1].pins = 33;
    if (madt_check_pins(&topology)) {
        return false;
    }
    topology.io[1].pins = 24;
    topology.io[0].base = UINT32_MAX - 22;
    if (madt_check_pins(&topology)) {
        return false;
    }
    const struct {
        uint8_t *field;
        uint8_t value;
    } invalid[] = {
        {&data.unknown[1], 0}, {&data.unknown[1], 4}, {&data.low[1], 11},
        {&data.high[2], 10}, {&data.high[5], 0}, {&data.high[8], 0},
        {&data.mouse[2], 1}, {&data.mouse[3], 0}, {&data.mouse[8], 2},
        {&data.mouse[8], 8}, {&data.mouse[4], 2}, {&data.offline[3], 4},
        {&data.offline[2], 18}, {&data.active[4], 3}, {&data.relocation[4], 1}
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        const uint8_t saved = *invalid[i].field;
        *invalid[i].field = invalid[i].value;
        if (madt_parse(&data.header, &topology)) {
            return false;
        }
        *invalid[i].field = saved;
    }
    data.header.length -= 2;
    return !madt_parse(&data.header, &topology);
}
