#include "pci_internal.h"
#include "../memory/guard.h"

#include <scene/log.h>
#include <scene/physical.h>

#define CHUNK_SIZE 28U

struct chunk {
    struct chunk *next;
    struct scene_pci_function items[CHUNK_SIZE];
};
_Static_assert(sizeof(struct chunk) <= SCENE_PAGE_SIZE, "PCI snapshot page");

struct inventory {
    struct chunk *head, *tail;
    size_t count;
};

static struct inventory devices;
const struct scene_boot_info *pci_boot;

static struct scene_pci_function *append(struct inventory *pending, uint64_t offset) {
    const size_t position = pending->count % CHUNK_SIZE;
    if (!position) {
        uint64_t physical;
        if (!scene_physical_allocate(&physical)) {
            return 0;
        }
        struct chunk *page = (void *)(uintptr_t)(offset + physical);
        page->next = 0;
        if (pending->tail) {
            pending->tail->next = page;
        } else {
            pending->head = page;
        }
        pending->tail = page;
    }
    ++pending->count;
    return &pending->tail->items[position];
}

bool pci_decode_bars(const uint32_t *values, unsigned count, struct scene_pci_bar bars[6]) {
    if (count > 6) {
        return false;
    }
    bool ok = true;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t low = values[i];
        if (!low || low == UINT32_MAX) {
            continue;
        }
        struct scene_pci_bar *bar = &bars[i];
        if (low & 1U) {
            bar->kind = SCENE_PCI_IO;
            bar->address = low & ~3U;
            continue;
        }
        const unsigned type = (low >> 1) & 3U;
        if (type == 3 || (type == 2 && i + 1U == count)) {
            ok = false;
            continue;
        }
        bar->address = low & ~15U;
        bar->prefetch = (low & 8U) != 0;
        bar->kind = type == 0 ? SCENE_PCI_MEMORY32 :
            type == 1 ? SCENE_PCI_MEMORY_LOW : SCENE_PCI_MEMORY64;
        if (type == 2) {
            bar->address |= (uint64_t)values[++i] << 32;
        }
    }
    return ok;
}

/* Only publish capability offsets after walking the entire conventional list.
 * Never follow pointers outside the 256-byte header or into fixed registers. */
void pci_capabilities(const struct pci_view *view, struct scene_pci_function *f) {
    const unsigned type = f->header & 127U;
    if (!(f->status & 16U) || type > 2) {
        return;
    }
    unsigned p = pci_get(view, type == 2 ? 0x14 : 0x34) & 255U;
    uint8_t msi = 0, msix = 0, express = 0;
    uint64_t visited = 0;
    while (p) {
        const uint64_t mask = UINT64_C(1) << (p / 4U);
        if ((p & 3U) || p < (type == 2 ? 0x48U : 0x40U) || (visited & mask)) {
            f->malformed_caps = true;
            return;
        }
        visited |= mask;
        const uint32_t cap = pci_get(view, p);
        const unsigned id = cap & 255U;
        unsigned words = 1;
        if (id == 5) {
            words = 3U + ((cap >> 23) & 1U) + 2U * ((cap >> 24) & 1U);
        } else if (id == 0x11 || id == 0x10) {
            words = 3;
        }
        const uint64_t rest = ((UINT64_C(1) << words) - 2U) << (p / 4U);
        if (id == 255U || (id == 5 && msi) || (id == 0x11 && msix) || (id == 0x10 && express) ||
                p + 4U * words > 256U || (visited & rest)) {
            f->malformed_caps = true;
            return;
        }
        visited |= rest;
        if (id == 5) {
            msi = (uint8_t)p;
        } else if (id == 0x11) {
            msix = (uint8_t)p;
        } else if (id == 0x10) {
            express = (uint8_t)p;
        }
        p = (cap >> 8) & 255U;
    }
    f->msi = msi;
    f->msix = msix;
    f->express = express;
}

static void describe(struct scene_pci_function *f, const struct pci_view *view, uint32_t id) {
    const uint32_t class_rev = pci_get(view, 8);
    const uint32_t control = pci_get(view, 4);
    *f = (struct scene_pci_function){
        .address = view->address, .vendor = (uint16_t)id, .device = (uint16_t)(id >> 16),
        .command = (uint16_t)control, .status = (uint16_t)(control >> 16),
        .class_code = (uint8_t)(class_rev >> 24), .subclass = (uint8_t)(class_rev >> 16),
        .interface = (uint8_t)(class_rev >> 8), .revision = (uint8_t)class_rev,
        .header = (uint8_t)(pci_get(view, 12) >> 16)
    };
    const unsigned type = f->header & 127U;
    if (type <= 1) {
        const uint32_t irq = pci_get(view, 0x3c);
        f->interrupt_line = (uint8_t)irq;
        f->interrupt_pin = (uint8_t)(irq >> 8);
        const unsigned count = type == 1 ? 2U : 6U;
        uint32_t values[6];
        for (unsigned i = 0; i < count; ++i) {
            values[i] = pci_get(view, 0x10 + i * 4U);
        }
        f->malformed_bars = !pci_decode_bars(values, count, f->bars);
        if (type == 1) {
            const uint32_t buses = pci_get(view, 0x18);
            f->primary = (uint8_t)buses;
            f->secondary = (uint8_t)(buses >> 8);
            f->subordinate = (uint8_t)(buses >> 16);
        }
    }
    pci_capabilities(view, f);
}

static bool scan_bus(struct inventory *pending, uint64_t offset, uint16_t segment, uint8_t bus) {
    for (uint8_t slot = 0; slot < 32; ++slot) {
        unsigned functions = 1;
        for (uint8_t n = 0; n < functions; ++n) {
            struct pci_view view;
            if (!pci_open(&view, (struct scene_pci_address){segment, bus, slot, n})) {
                return false;
            }
            const uint32_t id = pci_get(&view, 0);
            if ((uint16_t)id != UINT16_MAX && (uint16_t)id != 0) {
                struct scene_pci_function *f = append(pending, offset);
                if (!f) {
                    pci_close(&view);
                    return false;
                }
                describe(f, &view, id);
                if (!n && (f->header & 128U)) {
                    functions = 8;
                }
            }
            pci_close(&view);
        }
    }
    return true;
}

bool scene_pci_init(const struct scene_boot_info *boot) {
    if (!pci_windows_init(boot)) {
        return false;
    }
    /* Walk every firmware bus once, including extra roots. Do not follow
     * bridge chains recursively or allocate bus numbers on live hardware. */
    struct inventory pending = {0};
    for (size_t i = 0; i < pci_window_count(); ++i) {
        const struct pci_window w = pci_window_at(i);
        for (unsigned bus = w.first; bus <= w.last; ++bus) {
            if (!scan_bus(&pending, boot->hhdm_offset, w.segment, (uint8_t)bus)) {
                while (pending.head) {
                    struct chunk *page = pending.head;
                    pending.head = page->next;
                    if (!scene_physical_free((uintptr_t)page - boot->hhdm_offset)) {
                        scene_panic("Failed to release PCI inventory");
                    }
                }
                return false;
            }
        }
    }
    devices = pending;
    pci_boot = boot;
    return true;
}

size_t scene_pci_count(void) {
    return devices.count;
}

const struct scene_pci_function *scene_pci_at(size_t index) {
    if (index >= devices.count) {
        return 0;
    }
    const struct chunk *page = devices.head;
    for (; index >= CHUNK_SIZE; index -= CHUNK_SIZE) {
        page = page->next;
    }
    return &page->items[index];
}

const struct scene_pci_function *scene_pci_find(uint8_t class_code, uint8_t subclass,
        uint8_t interface, size_t index) {
    size_t remaining = devices.count;
    for (const struct chunk *p = devices.head; p; p = p->next) {
        for (size_t i = 0; i < CHUNK_SIZE && remaining; ++i, --remaining) {
            const struct scene_pci_function *f = &p->items[i];
            if (class_code == f->class_code && subclass == f->subclass &&
                    interface == f->interface && !index--) {
                return f;
            }
        }
    }
    return 0;
}

bool pci_known(const struct scene_pci_function *function) {
    size_t remaining = devices.count;
    for (const struct chunk *p = devices.head; p; p = p->next) {
        for (size_t i = 0; i < CHUNK_SIZE && remaining; ++i, --remaining) {
            if (&p->items[i] == function) {
                return true;
            }
        }
    }
    return false;
}

bool scene_pci_read32(const struct scene_pci_function *function, unsigned offset, uint32_t *value) {
    if (!value || (offset & 3U) || !pci_known(function) ||
            offset >= (scene_pci_ecam(function->address) ? 4096U : 256U)) {
        return false;
    }
    const bool locked = scene_memory_guard_enter();
    struct pci_view view;
    const bool ok = pci_open(&view, function->address);
    if (ok) {
        *value = pci_get(&view, offset);
        pci_close(&view);
    }
    scene_memory_guard_leave(locked);
    return ok;
}
