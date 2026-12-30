#include "pci_internal.h"
#include "../memory/guard.h"

#include <scene/arch.h>
#include <scene/cpu.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/paging.h>
#include <scene/pci_driver.h>
#include <scene/physical.h>

#define IO_ENABLE 1U
#define MEM_ENABLE 2U
#define MASTER 4U
#define INTX_DISABLE 1024U
#define MMIO_START UINT64_C(0xffffe10000000000)
#define MMIO_END UINT64_C(0xffffe20000000000)
#define PAGE_MASK (SCENE_PAGE_SIZE - 1U)

struct owner;
struct mapping {
    struct mapping *next;
    struct owner *owner;
    uint64_t physical, virtual, length;
};

struct allocation {
    struct allocation *next;
    struct scene_dma_buffer buffer;
};

struct msix_layout {
    unsigned bar, pending_bar;
    uint64_t offset, pending_offset;
    uint64_t length, pending_length;
};

struct owner {
    struct owner *next;
    scene_pci_handle handle;
    const struct scene_pci_function *function;
    struct allocation *allocations;
    uint64_t size[6];
    uint16_t saved, command;
    struct msix_layout msix;
    struct scene_arch_message message;
    scene_message_handler handler;
    void *context;
    volatile uint32_t *entries;
    uint32_t original[4];
    uint16_t control;
};

static struct owner *owners;
static struct mapping *regions;
static scene_pci_handle next_handle = 1;
static uint64_t next_cookie = 1;

static bool available(void) {
    return scene_arch_interrupts_enabled() && scene_cpu_current() == 0;
}

static void discard(void *object) {
    if (!scene_heap_free(object)) {
        scene_panic("Invalid PCI resource ownership");
    }
}

static struct owner *lookup(scene_pci_handle handle) {
    for (struct owner *o = owners; o; o = o->next) {
        if (o->handle == handle) {
            return o;
        }
    }
    return 0;
}

static bool set_command(struct pci_view *view, uint16_t value) {
    pci_set16(view, 4, value);
    return (uint16_t)pci_get(view, 4) == value;
}

static bool current(struct pci_view *view, const struct scene_pci_function *f) {
    return pci_get(view, 0) == ((uint32_t)f->device << 16 | f->vendor) &&
        (!f->msi || !(pci_get(view, f->msi) & (1U << 16))) &&
        (!f->msix || !(pci_get(view, f->msix) & (1U << 31)));
}

static bool distinct(const struct owner *o, unsigned index, uint64_t base, uint64_t size) {
    /* Also exclude assigned starts on devices we do not control. Never
     * size a BAR on another function to discover its far end. */
    for (size_t i = 0; i < scene_pci_count(); ++i) {
        const struct scene_pci_function *f = scene_pci_at(i);
        for (unsigned j = 0; j < 6; ++j) {
            const struct scene_pci_bar *bar = &f->bars[j];
            if ((f != o->function || j != index) && bar->kind != SCENE_PCI_IO &&
                    bar->address >= base && bar->address - base < size) {
                return false;
            }
        }
    }
    for (const struct owner *other = owners; other; other = other->next) {
        for (unsigned i = 0; i < 6; ++i) {
            const uint64_t address = other->function->bars[i].address;
            if (other->size[i] && address < base + size && base < address + other->size[i]) {
                return false;
            }
        }
    }
    return true;
}

static bool measure(struct pci_view *view, struct owner *o, unsigned i) {
    const struct scene_pci_bar *bar = &o->function->bars[i];
    if (bar->kind == SCENE_PCI_UNUSED || bar->kind == SCENE_PCI_IO) {
        return true;
    }
    const bool wide = bar->kind == SCENE_PCI_MEMORY64;
    if (!bar->address || bar->kind == SCENE_PCI_MEMORY_LOW || (wide && i == 5)) {
        return false;
    }
    const unsigned reg = 0x10U + i * 4U;
    const uint32_t low = pci_get(view, reg);
    const uint32_t high = wide ? pci_get(view, reg + 4U) : 0;
    const uint32_t attr = (wide ? 4U : 0U) | (bar->prefetch ? 8U : 0U);
    if ((low & 15U) != attr || (((uint64_t)high << 32) | (low & ~15U)) != bar->address) {
        return false;
    }
    /* Decoding is disabled. Restore both halves before validating the mask. */
    pci_set_bar(view, i, UINT32_MAX);
    if (wide) {
        pci_set_bar(view, i + 1U, UINT32_MAX);
    }
    const uint32_t mask = pci_get(view, reg);
    const uint32_t upper = wide ? pci_get(view, reg + 4U) : UINT32_MAX;
    if (wide) {
        pci_set_bar(view, i + 1U, high);
    }
    pci_set_bar(view, i, low);
    if (pci_get(view, reg) != low || (wide && pci_get(view, reg + 4U) != high)) {
        scene_panic("PCI BAR restoration failed");
    }
    const uint64_t size = ~(((uint64_t)upper << 32) | (mask & ~15U)) + 1U;
    if ((mask & 15U) != attr || !size || (size & (size - 1U)) ||
            (bar->address & (size - 1U)) || !pci_mmio_span(pci_boot, bar->address, size) ||
            !distinct(o, i, bar->address, size)) {
        return false;
    }
    o->size[i] = size;
    return true;
}

static bool msix_layout(const struct owner *o, const struct pci_view *view, struct msix_layout *m) {
    const unsigned cap = o->function->msix;
    if (!cap) {
        return true;
    }
    const uint32_t control = pci_get(view, cap);
    const unsigned count = ((control >> 16) & 0x7ffU) + 1U;
    const uint32_t table = pci_get(view, cap + 4U);
    const uint32_t pending = pci_get(view, cap + 8U);
    *m = (struct msix_layout){
        table & 7U, pending & 7U, table & ~7U, pending & ~7U,
        count * 16U, ((count + 63U) / 64U) * 8U
    };
    return (control & 0xffU) == 0x11 && m->bar < 6 && m->pending_bar < 6 &&
        m->offset + m->length <= o->size[m->bar] &&
        m->pending_offset + m->pending_length <= o->size[m->pending_bar] &&
        (m->bar != m->pending_bar || m->pending_offset >= m->offset + m->length ||
            m->offset >= m->pending_offset + m->pending_length);
}

static bool prepare(struct owner *o) {
    struct pci_view view;
    const struct scene_pci_function *f = o->function;
    if (!pci_edit(&view, f->address)) {
        return false;
    }
    if (!current(&view, f)) {
        pci_close(&view);
        return false;
    }
    o->saved = (uint16_t)pci_get(&view, 4);
    const uint16_t off = (uint16_t)((o->saved & ~(IO_ENABLE | MEM_ENABLE | MASTER)) | INTX_DISABLE);
    bool ok = set_command(&view, off);
    bool memory = false;
    for (unsigned i = 0; ok && i < 6; ++i) {
        ok = measure(&view, o, i);
        memory |= o->size[i] != 0;
    }
    o->command = off | MEM_ENABLE;
    ok = ok && memory && msix_layout(o, &view, &o->msix) && set_command(&view, o->command);
    if (!ok && !set_command(&view, o->saved)) {
        scene_panic("PCI command restoration failed");
    }
    pci_close(&view);
    return ok;
}

/* Display BAR sizing temporarily disables decoding. Never disturb VGA,
 * a firmware framebuffer, or a display selected by another boot mode. */
static bool unclaimed_display(const struct scene_pci_function *f) {
    if (!pci_boot || pci_boot->console || f->vendor != 0x1af4 || f->device != 0x1050 ||
            f->subclass != 0x80 || f->interface) {
        return false;
    }
    const struct scene_framebuffer *fb = pci_boot->framebuffer;
    if (!fb) {
        return pci_boot->virtio_gpu;
    }
    /* A separate renderer may coexist only with a positively identified
     * QEMU standard VGA framebuffer. Never size the VGA BARs themselves. */
    const struct scene_pci_function *vga = scene_pci_find(3, 0, 0, 0);
    const uintptr_t address = (uintptr_t)fb->address;
    return pci_boot->virgl && vga && vga->vendor == 0x1234 && vga->device == 0x1111 &&
        (vga->command & MEM_ENABLE) && !vga->malformed_bars && vga->bars[0].kind == SCENE_PCI_MEMORY32 &&
        pci_boot->hhdm_offset && address > pci_boot->hhdm_offset &&
        address - pci_boot->hhdm_offset == vga->bars[0].address;
}

scene_pci_handle scene_pci_claim(const struct scene_pci_function *f) {
    if (!available() || !pci_known(f) || (f->header & 0x7fU) || f->malformed_bars ||
            f->malformed_caps || (f->class_code == 3 && !unclaimed_display(f)) || f->class_code == 6) {
        return 0;
    }
    const bool locked = scene_memory_guard_enter();
    bool free = next_handle != 0;
    for (const struct owner *p = owners; p; p = p->next) {
        if (p->function == f) {
            free = false;
        }
    }
    scene_pci_handle handle = 0;
    struct owner *o = free ? scene_heap_allocate(sizeof(*o), _Alignof(struct owner)) : 0;
    if (o) {
        *o = (struct owner){.function = f};
        if (prepare(o)) {
            o->handle = handle = next_handle++;
            o->next = owners;
            owners = o;
        } else {
            discard(o);
        }
    }
    scene_memory_guard_leave(locked);
    return handle;
}

uint64_t scene_pci_bar_size(scene_pci_handle handle, unsigned index) {
    if (!available() || index >= 6) {
        return 0;
    }
    const bool locked = scene_memory_guard_enter();
    const struct owner *o = lookup(handle);
    const uint64_t size = o ? o->size[index] : 0;
    scene_memory_guard_leave(locked);
    return size;
}

static void unmap_pages(uint64_t base, uint64_t size) {
    while (size) {
        size -= SCENE_PAGE_SIZE;
        if (!scene_paging_unmap(base + size, 0)) {
            scene_panic("Lost PCI MMIO mapping");
        }
    }
}

static volatile void *map_range(struct owner *o, uint64_t address, uint64_t length) {
    const uint64_t base = address & ~PAGE_MASK;
    const uint64_t bytes = (address + length + PAGE_MASK - base) & ~PAGE_MASK;
    if (!pci_mmio_span(pci_boot, base, bytes) || bytes > MMIO_END - MMIO_START) {
        return 0;
    }
    uint64_t candidate = MMIO_START;
    struct mapping **slot = &regions;
    for (struct mapping *p = regions; p; p = p->next) {
        if (p->physical < base + bytes && base < p->physical + p->length) {
            if (p->owner == o && p->physical <= base && base + bytes <= p->physical + p->length) {
                return (volatile void *)(uintptr_t)(p->virtual + address - p->physical);
            }
            return 0;
        }
        if (*slot == p && p->virtual - candidate < bytes + SCENE_PAGE_SIZE) {
            candidate = p->virtual + p->length + SCENE_PAGE_SIZE;
            slot = &p->next;
        }
    }
    if (candidate >= MMIO_END || bytes > MMIO_END - candidate) {
        return 0;
    }
    struct mapping *m = scene_heap_allocate(sizeof(*m), _Alignof(struct mapping));
    if (!m) {
        return 0;
    }
    for (uint64_t i = 0; i < bytes; i += SCENE_PAGE_SIZE) {
        if (!scene_paging_map(candidate + i, base + i, SCENE_PAGE_WRITABLE | SCENE_PAGE_DEVICE)) {
            unmap_pages(candidate, i);
            discard(m);
            return 0;
        }
    }
    *m = (struct mapping){*slot, o, base, candidate, bytes};
    *slot = m;
    return (volatile void *)(uintptr_t)(candidate + address - base);
}

volatile void *scene_pci_region(scene_pci_handle handle, unsigned index,
        uint64_t offset, size_t length) {
    if (!available() || index >= 6 || !length) {
        return 0;
    }
    const bool locked = scene_memory_guard_enter();
    struct owner *o = lookup(handle);
    volatile void *result = 0;
    if (o && offset < o->size[index] && length <= o->size[index] - offset) {
        const struct msix_layout *m = &o->msix;
        const bool table = index == m->bar && offset < m->offset + m->length &&
            m->offset < offset + length;
        const bool pending = index == m->pending_bar && offset < m->pending_offset + m->pending_length &&
            m->pending_offset < offset + length;
        if (!table && !pending) {
            result = map_range(o, o->function->bars[index].address + offset, length);
        }
    }
    scene_memory_guard_leave(locked);
    return result;
}

/* One completion vector per endpoint. Reserve entry zero only on an
 * inactive, fully masked table. No other vector becomes enabled implicitly. */
static bool configure_message(struct owner *o, struct pci_view *view,
        scene_message_handler handler, void *context) {
    const unsigned cap = o->function->msix;
    const uint16_t control = (uint16_t)(pci_get(view, cap) >> 16);
    const struct msix_layout *m = &o->msix;
    struct msix_layout now;
    if ((control & 0x8000U) || !msix_layout(o, view, &now) ||
            m->bar != now.bar || m->pending_bar != now.pending_bar || m->offset != now.offset ||
            m->pending_offset != now.pending_offset || m->length != now.length) {
        return false;
    }
    const unsigned count = (unsigned)(m->length / 16U);
    volatile uint32_t *entries = map_range(o, o->function->bars[m->bar].address + m->offset, m->length);
    if (!entries) {
        return false;
    }
    for (unsigned i = 0; i < count; ++i) {
        if (!(entries[4U * i + 3U] & 1U)) {
            return false;
        }
    }
    if (!scene_arch_message_attach(handler, context, &o->message)) {
        return false;
    }
    for (unsigned i = 0; i < 4; ++i) {
        o->original[i] = entries[i];
    }
    entries[0] = (uint32_t)o->message.address;
    entries[1] = (uint32_t)(o->message.address >> 32);
    entries[2] = o->message.data;
    const uint16_t enabled = (uint16_t)((control | 0x8000U) & ~0x4000U);
    pci_set16(view, cap + 2U, enabled);
    if ((pci_get(view, cap) >> 16) != enabled || entries[0] != (uint32_t)o->message.address ||
            entries[1] || entries[2] != o->message.data) {
        pci_set16(view, cap + 2U, control);
        if ((pci_get(view, cap) >> 16) != control) {
            scene_panic("Cannot disable invalid MSI-X route");
        }
        for (unsigned i = 0; i < 3; ++i) {
            entries[i] = o->original[i];
        }
        (void)scene_arch_message_detach(handler, context, &o->message);
        return false;
    }
    o->handler = handler;
    o->context = context;
    o->control = control;
    o->entries = entries;
    entries[3] = o->original[3] & ~1U;
    (void)entries[3];
    return true;
}

bool scene_pci_msix_attach(scene_pci_handle handle, scene_message_handler handler, void *context) {
    if (!available() || !handler) {
        return false;
    }
    const bool locked = scene_memory_guard_enter();
    struct owner *o = lookup(handle);
    struct pci_view view;
    bool attached = false;
    if (o && !o->handler && o->function->msix && !(o->command & MASTER) &&
            pci_edit(&view, o->function->address)) {
        attached = current(&view, o->function) && configure_message(o, &view, handler, context);
        pci_close(&view);
    }
    scene_memory_guard_leave(locked);
    return attached;
}

bool scene_pci_msix_detach(scene_pci_handle handle) {
    if (!available()) {
        return false;
    }
    const bool locked = scene_memory_guard_enter();
    struct owner *o = lookup(handle);
    struct pci_view view;
    bool ok = false;
    if (o && o->handler && o->entries && !(o->command & MASTER) && pci_edit(&view, o->function->address)) {
        const unsigned cap = o->function->msix;
        o->entries[3] = o->original[3];
        (void)o->entries[3];
        pci_set16(&view, cap + 2U, o->control);
        if ((pci_get(&view, cap) >> 16) == o->control &&
                scene_arch_message_detach(o->handler, o->context, &o->message)) {
            for (unsigned i = 0; i < 3; ++i) {
                o->entries[i] = o->original[i];
            }
            o->handler = 0;
            o->entries = 0;
            ok = true;
        }
        pci_close(&view);
    }
    scene_memory_guard_leave(locked);
    return ok;
}

/* Conventional MSI, one message. The device remains quiescent through
 * programming. The 32-bit destination fits both address formats. */
static void msi_word(struct pci_view *view, unsigned reg, uint32_t word) {
    pci_set16(view, reg, (uint16_t)word);
    pci_set16(view, reg + 2U, (uint16_t)(word >> 16));
}

static void restore_msi(struct owner *o, struct pci_view *view) {
    const unsigned cap = o->function->msi;
    const bool wide = (o->control & 128U) != 0;
    const unsigned data = cap + (wide ? 12U : 8U);
    pci_set16(view, cap + 2U, o->control);
    if (pci_get(view, cap) >> 16 != o->control) {
        scene_panic("Cannot disable MSI");
    }
    msi_word(view, cap + 4U, o->original[0]);
    if (wide) {
        msi_word(view, cap + 8U, o->original[1]);
    }
    pci_set16(view, data, (uint16_t)o->original[2]);
    if (o->control & 256U) {
        msi_word(view, data + 4U, o->original[3]);
    }
    if (pci_get(view, cap + 4U) != o->original[0] ||
        (wide && pci_get(view, cap + 8U) != o->original[1]) ||
        pci_get(view, data) != o->original[2] ||
        ((o->control & 256U) && pci_get(view, data + 4U) != o->original[3])) {
        scene_panic("Cannot restore MSI registers");
    }
}

static bool configure_msi(struct owner *o, struct pci_view *view,
        scene_message_handler handler, void *context) {
    const unsigned cap = o->function->msi;
    const uint32_t header = pci_get(view, cap);
    const uint16_t flags = (uint16_t)(header >> 16);
    const bool wide = (flags & 128U) != 0;
    const unsigned data = cap + (wide ? 12U : 8U);
    if ((header & 255U) != 5 || (flags & 1U) || data + ((flags & 256U) ? 12U : 4U) > 256U ||
        !scene_arch_message_attach(handler, context, &o->message)) {
        return false;
    }
    o->control = flags;
    o->original[0] = pci_get(view, cap + 4U);
    o->original[1] = wide ? pci_get(view, cap + 8U) : 0;
    o->original[2] = pci_get(view, data);
    o->original[3] = (flags & 256U) ? pci_get(view, data + 4U) : 0;
    msi_word(view, cap + 4U, (uint32_t)o->message.address);
    if (wide) {
        msi_word(view, cap + 8U, 0);
    }
    pci_set16(view, data, (uint16_t)o->message.data);
    if (flags & 256U) {
        msi_word(view, data + 4U, o->original[3] & ~1U);
    }
    const uint16_t enabled = (uint16_t)((flags & ~0x70U) | 1U);
    pci_set16(view, cap + 2U, enabled);
    if (pci_get(view, cap) >> 16 != enabled || pci_get(view, cap + 4U) != o->message.address ||
        (wide && pci_get(view, cap + 8U)) || (uint16_t)pci_get(view, data) != o->message.data ||
        ((flags & 256U) && (pci_get(view, data + 4U) & 1U))) {
        restore_msi(o, view);
        (void)scene_arch_message_detach(handler, context, &o->message);
        return false;
    }
    o->handler = handler;
    o->context = context;
    return true;
}

bool scene_pci_msi_attach(scene_pci_handle handle, scene_message_handler handler, void *context) {
    if (!available() || !handler) {
        return false;
    }
    const bool locked = scene_memory_guard_enter();
    struct owner *o = lookup(handle);
    struct pci_view view;
    bool attached = false;
    if (o && !o->handler && o->function->msi && !(o->command & MASTER) &&
        pci_edit(&view, o->function->address)) {
        attached = current(&view, o->function) && configure_msi(o, &view, handler, context);
        pci_close(&view);
    }
    scene_memory_guard_leave(locked);
    return attached;
}

bool scene_pci_msi_detach(scene_pci_handle handle) {
    if (!available()) {
        return false;
    }
    const bool locked = scene_memory_guard_enter();
    struct owner *o = lookup(handle);
    struct pci_view view;
    bool ok = false;
    if (o && o->handler && !o->entries && !(o->command & MASTER) &&
        pci_edit(&view, o->function->address)) {
        restore_msi(o, &view);
        ok = scene_arch_message_detach(o->handler, o->context, &o->message);
        if (ok) {
            o->handler = 0;
            o->context = 0;
        }
        pci_close(&view);
    }
    scene_memory_guard_leave(locked);
    return ok;
}

bool scene_pci_master(scene_pci_handle handle, bool enable) {
    if (!available()) {
        return false;
    }
    const bool locked = scene_memory_guard_enter();
    struct owner *o = lookup(handle);
    struct pci_view view;
    bool ok = false;
    if (o && (!enable || o->allocations) && pci_edit(&view, o->function->address)) {
        const uint16_t value = enable ? o->command | MASTER : (uint16_t)(o->command & ~MASTER);
        ok = (uint16_t)pci_get(&view, 4) == o->command && set_command(&view, value);
        if (ok) {
            o->command = value;
        }
        pci_close(&view);
    }
    scene_memory_guard_leave(locked);
    return ok;
}

bool scene_pci_dma_allocate(scene_pci_handle handle, size_t pages, size_t alignment_pages,
        struct scene_dma_buffer *buffer) {
    if (!available() || !buffer || !pages || pages > SIZE_MAX / SCENE_PAGE_SIZE ||
            buffer->cookie || buffer->cpu || buffer->size || buffer->bus) {
        return false;
    }
    const bool locked = scene_memory_guard_enter();
    struct owner *o = lookup(handle);
    struct allocation *a = o && next_cookie ? scene_heap_allocate(sizeof(*a), _Alignof(struct allocation)) : 0;
    uint64_t physical;
    bool ok = false;
    if (a && scene_physical_allocate_contiguous(pages, alignment_pages, &physical)) {
        a->buffer = (struct scene_dma_buffer){
            (void *)(uintptr_t)(physical + pci_boot->hhdm_offset), physical, pages * SCENE_PAGE_SIZE, next_cookie++
        };
        memset(a->buffer.cpu, 0, a->buffer.size);
        a->next = o->allocations;
        o->allocations = a;
        *buffer = a->buffer;
        ok = true;
    } else if (a) {
        discard(a);
    }
    scene_memory_guard_leave(locked);
    return ok;
}

bool scene_pci_dma_free(scene_pci_handle handle, struct scene_dma_buffer *buffer) {
    if (!available() || !buffer) {
        return false;
    }
    const bool locked = scene_memory_guard_enter();
    struct owner *o = lookup(handle);
    bool ok = false;
    if (o && !(o->command & MASTER)) {
        struct allocation **slot = &o->allocations;
        while (*slot) {
            struct allocation *a = *slot;
            if (buffer->cpu == a->buffer.cpu && buffer->bus == a->buffer.bus &&
                    buffer->size == a->buffer.size && buffer->cookie == a->buffer.cookie) {
                memset(buffer->cpu, 0, buffer->size);
                if (!scene_physical_free_contiguous(buffer->bus, buffer->size / SCENE_PAGE_SIZE)) {
                    scene_panic("Lost PCI DMA pages");
                }
                *slot = a->next;
                *buffer = (struct scene_dma_buffer){0};
                discard(a);
                ok = true;
                break;
            }
            slot = &a->next;
        }
    }
    scene_memory_guard_leave(locked);
    return ok;
}

bool scene_pci_release(scene_pci_handle handle) {
    if (!available()) {
        return false;
    }
    const bool locked = scene_memory_guard_enter();
    struct owner **slot = &owners;
    while (*slot && (*slot)->handle != handle) {
        slot = &(*slot)->next;
    }
    struct owner *o = *slot;
    struct pci_view view;
    bool released = false;
    if (o && !o->handler && !o->allocations && !(o->command & MASTER) && pci_edit(&view, o->function->address)) {
        if (current(&view, o->function) && set_command(&view, o->saved)) {
            struct mapping **link = &regions;
            while (*link) {
                struct mapping *m = *link;
                if (m->owner == o) {
                    *link = m->next;
                    unmap_pages(m->virtual, m->length);
                    discard(m);
                } else {
                    link = &m->next;
                }
            }
            *slot = o->next;
            discard(o);
            released = true;
        }
        pci_close(&view);
    }
    scene_memory_guard_leave(locked);
    return released;
}
