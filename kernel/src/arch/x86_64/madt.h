#ifndef SCENE_X86_MADT_H
#define SCENE_X86_MADT_H

#include "acpi.h"

#include <scene/irq.h>

#define MADT_MAX_IO 16U
#define MADT_MAX_CPUS 256U

struct madt_cpu {
    uint32_t apic_id, uid;
    bool enabled, online_capable;
};

struct madt_io {
    uint32_t address;
    uint32_t base;
    uint8_t id;
    uint8_t pins;
};

struct madt_route {
    uint32_t gsi;
    uint16_t flags;
    bool overridden;
};

struct madt_topology {
    uint64_t local;
    size_t io_count, cpu_count;
    struct madt_io io[MADT_MAX_IO];
    struct madt_cpu cpus[MADT_MAX_CPUS];
    struct madt_route legacy[SCENE_IRQ_LINE_COUNT];
};

/* Input is a checksum-verified ACPI table with the whole length readable. */
bool madt_parse(const struct scene_acpi_sdt_header *table, struct madt_topology *out);
const struct madt_cpu *madt_find_cpu(const struct madt_topology *t, uint32_t id);
bool madt_check_pins(const struct madt_topology *t);
bool madt_locate(const struct madt_topology *t, uint32_t gsi, size_t *controller, uint8_t *pin);
bool madt_route_irq(const struct madt_topology *t, unsigned irq, size_t *controller, uint8_t *pin);

#endif
