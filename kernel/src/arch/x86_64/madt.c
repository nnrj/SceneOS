#include "madt.h"

#include <scene/memory.h>
#include <scene/physical.h>

struct __attribute__((packed)) acpi_madt {
    struct scene_acpi_sdt_header header;
    uint32_t local;
    uint32_t flags;
    uint8_t entries[];
};

static uint32_t read32(const uint8_t *p) {
    uint32_t value;
    memcpy(&value, p, sizeof(value));
    return value;
}

static bool cpu(struct madt_topology *t, uint32_t id, uint32_t uid, uint32_t flags) {
    if (t->cpu_count == MADT_MAX_CPUS || id == UINT32_MAX || (flags & 3U) == 3U) {
        return false;
    }
    for (size_t i = 0; i < t->cpu_count; ++i) {
        if (t->cpus[i].apic_id == id || t->cpus[i].uid == uid) {
            return false;
        }
    }
    t->cpus[t->cpu_count++] = (struct madt_cpu){
        id, uid, (flags & 1U) != 0, (flags & 2U) != 0
    };
    return true;
}

const struct madt_cpu *madt_find_cpu(const struct madt_topology *t, uint32_t id) {
    for (size_t i = 0; i < t->cpu_count; ++i) {
        if (t->cpus[i].apic_id == id) {
            return &t->cpus[i];
        }
    }
    return 0;
}

static bool io(struct madt_topology *t, const uint8_t *p) {
    const uint32_t address = read32(p + 4), base = read32(p + 8);
    if (t->io_count == MADT_MAX_IO || !address || address % SCENE_PAGE_SIZE) {
        return false;
    }
    for (size_t i = 0; i < t->io_count; ++i) {
        if (t->io[i].address == address || t->io[i].base == base || t->io[i].id == p[2]) {
            return false;
        }
    }
    t->io[t->io_count++] = (struct madt_io){address, base, p[2], 0};
    return true;
}

static bool override(struct madt_topology *t, const uint8_t *p) {
    const unsigned irq = p[3];
    const uint16_t flags = (uint16_t)(p[8] | p[9] << 8);
    if (p[2] || irq >= SCENE_IRQ_LINE_COUNT || t->legacy[irq].overridden ||
            (flags & ~15U) || (flags & 3U) == 2 || ((flags >> 2) & 3U) == 2) {
        return false;
    }
    const uint32_t gsi = read32(p + 4);
    for (size_t i = 0; i < SCENE_IRQ_LINE_COUNT; ++i) {
        if (t->legacy[i].overridden && t->legacy[i].gsi == gsi) {
            return false;
        }
    }
    t->legacy[irq] = (struct madt_route){gsi, flags, true};
    return true;
}

bool madt_parse(const struct scene_acpi_sdt_header *table, struct madt_topology *out) {
    if (!table || !out || table->length < sizeof(struct acpi_madt) ||
            memcmp(table->signature, "APIC", 4)) {
        return false;
    }
    const struct acpi_madt *madt = (const void *)table;
    *out = (struct madt_topology){.local = madt->local};
    for (unsigned i = 0; i < SCENE_IRQ_LINE_COUNT; ++i) {
        out->legacy[i].gsi = i;
    }
    bool changed = false;
    size_t remaining = table->length - sizeof(*madt);
    const uint8_t *p = madt->entries;
    while (remaining) {
        if (remaining < 2 || p[1] < 2 || p[1] > remaining) {
            return false;
        }
        const size_t length = p[1];
        switch (p[0]) {
            case 0: /* Processor Local APIC */
                if (length < 8 || !cpu(out, p[3], p[2], read32(p + 4))) {
                    return false;
                }
                break;
            case 1: /* I/O APIC */
                if (length < 12 || !io(out, p)) {
                    return false;
                }
                break;
            case 2: /* Interrupt source override */
                if (length < 10 || !override(out, p)) {
                    return false;
                }
                break;
            case 5: /* Local APIC address override */
                if (length < 12 || changed) {
                    return false;
                }
                memcpy(&out->local, p + 4, sizeof(out->local));
                changed = true;
                break;
            case 9: /* Processor Local x2APIC */
                if (length < 16 || !cpu(out, read32(p + 4), read32(p + 12), read32(p + 8))) {
                    return false;
                }
                break;
            default:
                break;
        }
        remaining -= length;
        p += length;
    }
    for (size_t i = 0; i < out->io_count; ++i) {
        if (out->local == out->io[i].address) {
            return false;
        }
    }
    return out->local && out->local % SCENE_PAGE_SIZE == 0 && out->io_count && out->cpu_count;
}

bool madt_check_pins(const struct madt_topology *t) {
    for (size_t i = 0; i < t->io_count; ++i) {
        const struct madt_io *a = &t->io[i];
        const uint64_t end = (uint64_t)a->base + a->pins;
        /* IOREGSEL is eight bits. Each redirection needs two registers. */
        if (!a->pins || a->pins > 120U || end > (UINT64_C(1) << 32)) {
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            const struct madt_io *b = &t->io[j];
            if (b->base < end && a->base < (uint64_t)b->base + b->pins) {
                return false;
            }
        }
    }
    return t->io_count != 0;
}

bool madt_locate(const struct madt_topology *t, uint32_t gsi, size_t *controller, uint8_t *pin) {
    for (size_t i = 0; i < t->io_count; ++i) {
        const struct madt_io *io = &t->io[i];
        if (gsi >= io->base && gsi - io->base < io->pins) {
            *controller = i;
            *pin = (uint8_t)(gsi - io->base);
            return true;
        }
    }
    return false;
}

bool madt_route_irq(const struct madt_topology *t, unsigned irq, size_t *controller, uint8_t *pin) {
    if (irq >= SCENE_IRQ_LINE_COUNT || irq == 2) {
        return false;
    }
    /* A firmware override supersedes any implicit identity mapping. Never
     * let attach/detach of a second line mask the timer's redirection. */
    const struct madt_route *route = &t->legacy[irq];
    if (!route->overridden) {
        for (size_t i = 0; i < SCENE_IRQ_LINE_COUNT; ++i) {
            if (t->legacy[i].overridden && t->legacy[i].gsi == route->gsi) {
                return false;
            }
        }
    }
    return madt_locate(t, route->gsi, controller, pin);
}
