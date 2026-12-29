#include "xhci.h"

#include <scene/clock.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/physical.h>

#include "../core/thread_internal.h"

/* xHCI 1.2 sections 4.2, 4.3, 4.9 and 6.4. One page per ring segment
 * keeps each inside a 64 KiB boundary, including after link traversal. */
#define TYPE(t) ((uint32_t)(t) << 10)
#define IOC (1U << 5)
#define DIR_IN (1U << 16)
#define RING_COUNT 64U
#define EVENT_COUNT 128U
#define TIMEOUT UINT64_C(1000000000)
#define PORT_POWER (1U << 9)
#define PORT_CHANGE (0x7fU << 17)
#define PORT_RESET (1U << 4)
#define PORT_CONNECT_CHANGE (1U << 17)
#define PORT_ENABLED 2U
#define PORT_CONNECTED 1U
#define HALTED 1U
#define NOT_READY (1U << 11)
#define ERROR_BITS ((1U << 12) | (1U << 2))

_Static_assert(sizeof(struct trb) == 16, "xHCI TRB layout");

/* Page zero holds DCBAA, ERST and the scratchpad pointer array. Pages 1
 * and 2 hold command and event rings. Each slot owns five subsequent pages:
 * output context, input context, control ring, interrupt ring, data buffers. */
static size_t base(unsigned slot) {
    return 3U + (slot - 1U) * 5U;
}

static void *page(const struct xhci *h, size_t index) {
    return (uint8_t *)h->dma.cpu + index * SCENE_PAGE_SIZE;
}

static uint64_t bus(const struct xhci *h, size_t index) {
    return h->dma.bus + index * SCENE_PAGE_SIZE;
}

static struct xhci_ring ring(struct xhci *h, size_t index) {
    return (struct xhci_ring){page(h, index), bus(h, index), 0, 1};
}

static void write64(volatile uint32_t *reg, uint64_t value) {
    reg[0] = (uint32_t)value;
    reg[1] = (uint32_t)(value >> 32);
}

static void delay(uint64_t ns) {
    const uint64_t start = scene_clock_monotonic_ns();
    if (scene_thread_can_wait()) {
        (void)scene_thread_sleep_until(start + ns);
    }
    while (scene_clock_monotonic_ns() - start < ns) {
        scene_arch_cpu_relax();
    }
}

static bool wait_bits(volatile uint32_t *reg, uint32_t mask, uint32_t bits) {
    const uint64_t start = scene_clock_monotonic_ns();
    while ((*reg & mask) != bits) {
        if (scene_clock_monotonic_ns() - start >= TIMEOUT) {
            return false;
        }
        if (scene_thread_can_wait()) {
            (void)scene_thread_sleep_until(scene_clock_monotonic_ns() + UINT64_C(1000000));
        } else {
            scene_arch_cpu_relax();
        }
    }
    return true;
}

static bool reset(struct xhci *h) {
    if (!wait_bits(h->op + 1, NOT_READY, 0)) {
        return false;
    }
    h->op[0] = 0;
    if (!wait_bits(h->op + 1, HALTED, HALTED)) {
        return false;
    }
    h->op[0] = 2;
    return wait_bits(h->op, 2, 0) && wait_bits(h->op + 1, NOT_READY | HALTED, HALTED);
}

static bool protocols(struct xhci *h, const volatile uint32_t *cap) {
    unsigned off = cap[4] >> 16;
    bool found = false;
    for (unsigned count = 0; off; ++count) {
        if (off < 8 || off > 1020 || count >= 128) {
            return false;
        }
        const uint32_t header = cap[off];
        const unsigned id = header & 255U;
        if (id == 1 && (header & (1U << 16))) {
            /* Never take over a controller still held by legacy firmware. */
            return false;
        }
        if (id == 2 && (header >> 24) == 2 && cap[off + 1] == 0x20425355) {
            const uint32_t range = cap[off + 2];
            const unsigned first = range & 255U;
            const unsigned n = (range >> 8) & 255U;
            if (!first || !n || first + n > h->ports + 1U) {
                return false;
            }
            for (unsigned p = first; p < first + n; ++p) {
                if (h->usb2[p]) {
                    return false;
                }
                h->usb2[p] = 1;
                h->slot_type[p] = (uint8_t)(cap[off + 3] & 31U);
            }
            found = true;
        }
        const unsigned delta = (header >> 8) & 255U;
        off = delta ? off + delta : 0;
    }
    return found;
}

static void interrupt(void *context) {
    struct xhci *h = context;
    h->op[1] = 8; /* USBSTS.EINT */
    h->interrupter[0] = 3; /* IMAN.IP, keep IE */
    __atomic_fetch_add(&h->interrupts, 1, __ATOMIC_RELAXED);
    (void)scene_wait_queue_wake_one(&h->wake);
}

static bool allocate(struct xhci *h, unsigned scratch, bool wide) {
    const size_t pages = 3U + h->slots * 5U;
    if (scratch > 32 || !scene_pci_dma_allocate(h->owner, pages, 1, &h->dma) ||
        (scratch && !scene_pci_dma_allocate(h->owner, scratch, 1, &h->scratch)) ||
        (!wide && ((h->dma.bus + h->dma.size - 1U) >> 32 ||
                   (scratch && (h->scratch.bus + h->scratch.size - 1U) >> 32)))) {
        return false;
    }
    h->command = ring(h, 1);
    h->events = ring(h, 2);
    uint64_t *root = page(h, 0);
    root[256] = h->events.bus;
    root[257] = EVENT_COUNT;
    if (scratch) {
        root[0] = h->dma.bus + 0x900;
        for (unsigned i = 0; i < scratch; ++i) {
            root[288 + i] = h->scratch.bus + i * SCENE_PAGE_SIZE;
        }
    }
    return true;
}

bool xhci_start(struct xhci *h, const struct scene_pci_function *pci) {
    if (h->owner || !pci || pci->class_code != 12 || pci->subclass != 3 || pci->interface != 48) {
        return false;
    }
    h->owner = scene_pci_claim(pci);
    volatile uint32_t *cap = scene_pci_region(h->owner, 0, 0, SCENE_PAGE_SIZE);
    if (!cap || (cap[0] >> 16) < 0x100 || (cap[0] >> 16) > 0x12f) {
        return false;
    }
    const unsigned length = cap[0] & 255U;
    const uint32_t limits = cap[1], features = cap[4];
    const unsigned scratch = ((cap[2] >> 27) & 31U) | ((cap[2] >> 16) & 0x3e0U);
    h->ports = limits >> 24;
    h->slots = (limits & 255U) > XHCI_SLOTS ? XHCI_SLOTS : limits & 255U;
    h->stride = (features & 4U) ? 16 : 8; /* Context size in dwords. */
    if (length < 32 || (length & 3U) || !h->slots || !h->ports || h->ports > XHCI_PORTS ||
        !(limits & 0x7ff00U) || !protocols(h, cap)) {
        return false;
    }
    const uint32_t db = cap[5] & ~3U, rt = cap[6] & ~31U;
    const unsigned end = length + 0x400U + h->ports * 16U;
    if (db < end || rt < end ||
        ((uint64_t)db < (uint64_t)rt + 64 && (uint64_t)rt < (uint64_t)db + 4U * (h->slots + 1U))) {
        return false;
    }
    h->interrupter = scene_pci_region(h->owner, 0, (uint64_t)rt + 32, 32);
    h->doorbell = scene_pci_region(h->owner, 0, db, 4U * (h->slots + 1U));
    if (!h->interrupter || !h->doorbell) {
        return false;
    }
    h->op = cap + length / 4U;
    if (!reset(h) || !(h->op[2] & 1U) || !allocate(h, scratch, (features & 1U) != 0)) {
        return false;
    }
    h->msix = scene_pci_msix_attach(h->owner, interrupt, h);
    volatile uint32_t *ir = h->interrupter;
    h->op[14] = h->slots;
    write64(h->op + 12, h->dma.bus);
    write64(h->op + 6, h->command.bus | 1U);
    ir[1] = 1000; /* 250 microseconds */
    ir[2] = 1;
    write64(ir + 6, h->events.bus);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (!scene_pci_master(h->owner, true)) {
        return false;
    }
    h->master = true;
    write64(ir + 4, h->dma.bus + 0x800);
    ir[0] = h->msix ? 3 : 1;
    h->op[0] = h->msix ? 5 : 1;
    return wait_bits(h->op + 1, HALTED, 0);
}

bool xhci_stop(struct xhci *h) {
    if (!h->owner) {
        return true;
    }
    const bool stopped = !h->op || reset(h);
    if ((h->master && !scene_pci_master(h->owner, false)) || !stopped ||
        (h->msix && !scene_pci_msix_detach(h->owner)) ||
        (h->scratch.cpu && !scene_pci_dma_free(h->owner, &h->scratch)) ||
        (h->dma.cpu && !scene_pci_dma_free(h->owner, &h->dma)) || !scene_pci_release(h->owner)) {
        return false;
    }
    *h = (struct xhci){0};
    return true;
}

/* Reserve a complete TD before publishing its first cycle bit. There is
 * only one outstanding TD per pipe, so a link never overtakes the device. */
static uint64_t enqueue(struct xhci_ring *r, const struct trb *td, unsigned count) {
    const unsigned first = r->index;
    const unsigned initial = r->cycle;
    uint64_t address = 0;
    for (unsigned i = 0; i < count; ++i) {
        struct trb *entry = r->trbs + r->index;
        address = r->bus + r->index * sizeof(*entry);
        entry->parameter = td[i].parameter;
        entry->status = td[i].status;
        if (i) {
            __atomic_store_n(&entry->control, td[i].control | r->cycle, __ATOMIC_RELEASE);
        }
        if (++r->index == RING_COUNT - 1) {
            struct trb *link = r->trbs + r->index;
            link->parameter = r->bus;
            link->status = 0;
            __atomic_store_n(&link->control, TYPE(6) | 2U | r->cycle, __ATOMIC_RELEASE);
            r->cycle ^= 1;
            r->index = 0;
        }
    }
    __atomic_store_n(&r->trbs[first].control, td[0].control | initial, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return address;
}

static bool ready(void *context) {
    const struct xhci_ring *r = context;
    return (__atomic_load_n(&r->trbs[r->index].control, __ATOMIC_ACQUIRE) & 1U) == r->cycle;
}

static bool take(struct xhci *h, struct trb *event, uint64_t until) {
    struct xhci_ring *r = &h->events;
    while (!ready(r)) {
        if (h->op[1] & (HALTED | ERROR_BITS)) {
            h->failed = true;
            return false;
        }
        const uint64_t now = scene_clock_monotonic_ns();
        if (now >= until) {
            return false;
        }
        if (scene_thread_can_wait()) {
            (void)scene_thread_wait_until(&h->wake, ready, r, until);
        } else {
            scene_arch_cpu_relax();
        }
    }
    *event = r->trbs[r->index];
    if (++r->index == EVENT_COUNT) {
        r->index = 0;
        r->cycle ^= 1;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (!h->msix) {
        h->op[1] = 8;
        h->interrupter[0] = 1;
    }
    write64(h->interrupter + 6, (r->bus + r->index * sizeof(*event)) | 8U);
    return true;
}

void xhci_interrupt_in(struct xhci *h, struct xhci_device *d) {
    const struct trb read = {bus(h, base(d->slot) + 4U) + 2048, d->packet, TYPE(1) | IOC | 4U};
    d->pending = enqueue(&d->in, &read, 1);
    h->doorbell[d->slot] = d->endpoint;
}

static bool dispatch(struct xhci *h, const struct trb *e) {
    const unsigned type = (e->control >> 10) & 63U;
    const unsigned code = e->status >> 24;
    if (type == 34 && code == 1) {
        h->changed = true;
        return true;
    }
    const unsigned slot = e->control >> 24, endpoint = (e->control >> 16) & 31U;
    if (type != 32 || !slot || slot > h->slots || (e->control & 4U)) {
        return false;
    }
    struct xhci_device *d = h->devices + slot;
    if (endpoint != d->endpoint || !d->pending || d->pending != e->parameter) {
        return false;
    }
    d->pending = 0;
    const unsigned residue = e->status & 0xffffffU;
    if (!d->live) {
        return true;
    }
    if ((code != 1 && code != 13) || residue > d->packet) {
        scene_log_u64("xHCI interrupt transfer error: ", code);
        d->failed = true;
        h->changed = true;
        return true;
    }
    const uint8_t *bytes = page(h, base(slot) + 4U);
    usb_report(d, bytes + 2048, d->packet - residue);
    xhci_interrupt_in(h, d);
    return true;
}

void xhci_poll(struct xhci *h, uint64_t until) {
    struct trb event;
    for (unsigned i = 0; i < EVENT_COUNT && !h->failed && take(h, &event, until); ++i) {
        if (!dispatch(h, &event)) {
            scene_log_hex("Unexpected xHCI event: ", event.control);
            h->failed = true;
            return;
        }
        until = 0;
    }
}

/* Control requests can overlap periodic endpoints. Service their reports
 * while waiting for a specific command or EP0 status TRB. */
static unsigned completion(struct xhci *h, uint64_t address, unsigned slot, bool control) {
    const uint64_t end = scene_clock_monotonic_ns() + TIMEOUT;
    bool short_read = false;
    struct trb e;
    while (!h->failed && scene_clock_monotonic_ns() < end) {
        const uint64_t until = scene_clock_monotonic_ns() + (h->msix ? UINT64_C(10000000) : UINT64_C(1000000));
        if (!take(h, &e, until < end ? until : end)) {
            continue;
        }
        const unsigned type = (e.control >> 10) & 63U;
        const unsigned code = e.status >> 24;
        const unsigned target = e.control >> 24;
        if (control && type == 32 && target == slot && ((e.control >> 16) & 31U) == 1) {
            if (code == 13 && e.parameter != address) {
                short_read = true;
                continue;
            }
            if (code != 1 || short_read) {
                scene_log_u64("xHCI control transfer error: ", code);
                return 0;
            }
            if (e.parameter != address || (e.control & 4U)) {
                break;
            }
            return slot;
        }
        if (!control && type == 33) {
            if (e.parameter != address || !target || target > h->slots || (slot && target != slot)) {
                break;
            }
            if (code != 1) {
                scene_log_u64("xHCI command error: ", code);
                return 0;
            }
            return target;
        }
        if (!dispatch(h, &e)) {
            break;
        }
    }
    scene_log_line("xHCI completion timeout or invalid event");
    h->failed = true;
    return 0;
}

static unsigned command(struct xhci *h, unsigned type, unsigned slot, unsigned subtype, uint64_t ptr) {
    const struct trb cmd = {ptr, 0, TYPE(type) | (slot << 24) | (subtype << 16)};
    const uint64_t address = enqueue(&h->command, &cmd, 1);
    h->doorbell[0] = 0;
    return completion(h, address, slot, false);
}

bool xhci_control(struct xhci *h, struct xhci_device *d, uint8_t type, uint8_t request,
        uint16_t value, uint16_t index, uint8_t *data, uint16_t length) {
    if (length > USB_DESCRIPTOR_LIMIT || (length && !data) || h->failed || !d->slot ||
        d->slot > h->slots || h->devices + d->slot != d) {
        return false;
    }
    const bool input = (type & 128U) != 0;
    const uint64_t setup = type | ((uint64_t)request << 8) | ((uint64_t)value << 16) |
        ((uint64_t)index << 32) | ((uint64_t)length << 48);
    const uint32_t direction = length ? (input ? 3U : 2U) : 0U;
    struct trb request_td[3] = {
        {setup, 8, TYPE(2) | (1U << 6) | (direction << 16)}
    };
    unsigned count = 1;
    const size_t buffer = base(d->slot) + 4U;
    if (length) {
        if (input) {
            memset(page(h, buffer), 0, length);
        } else {
            memcpy(page(h, buffer), data, length);
        }
        request_td[count++] = (struct trb){
            bus(h, buffer), length, TYPE(3) | (input ? DIR_IN | 4U : 0U)
        };
    }
    request_td[count++] = (struct trb){0, 0, TYPE(4) | IOC | (input && length ? 0U : DIR_IN)};
    const uint64_t address = enqueue(&d->control, request_td, count);
    h->doorbell[d->slot] = 1;
    if (!completion(h, address, d->slot, true)) {
        return false;
    }
    if (input && length) {
        memcpy(data, page(h, buffer), length);
    }
    return true;
}

static volatile uint32_t *port_status(const struct xhci *h, unsigned port) {
    return h->op + 256U + (port - 1U) * 4U;
}

bool xhci_connected(struct xhci *h, unsigned port, bool *changed) {
    volatile uint32_t *reg = port_status(h, port);
    const uint32_t status = *reg;
    *changed = (status & PORT_CONNECT_CHANGE) != 0;
    if (status & PORT_CHANGE) {
        *reg = PORT_POWER | (status & PORT_CHANGE);
    }
    return (status & PORT_CONNECTED) != 0;
}

static uint32_t *input_context(struct xhci *h, struct xhci_device *d, unsigned add) {
    uint32_t *input = page(h, base(d->slot) + 1U);
    memset(input, 0, SCENE_PAGE_SIZE);
    input[1] = add;
    return input + h->stride;
}

static void set_pipe(uint32_t *ep, unsigned type, unsigned packet,
        unsigned interval, const struct xhci_ring *queue) {
    ep[0] = interval << 16;
    ep[1] = (packet << 16) | (type << 3) | 6U;
    ep[2] = (uint32_t)queue->bus | 1U;
    ep[3] = (uint32_t)(queue->bus >> 32);
    ep[4] = type == 4 ? 8 : (packet << 16) | packet;
}

struct xhci_device *xhci_address(struct xhci *h, unsigned port) {
    volatile uint32_t *reg = port_status(h, port);
    *reg = PORT_POWER | PORT_RESET;
    if (!wait_bits(reg, PORT_RESET, 0) || (*reg & 3U) != (PORT_ENABLED | PORT_CONNECTED)) {
        return 0;
    }
    delay(UINT64_C(10000000)); /* USB 2.0 reset recovery */
    const unsigned speed = (*reg >> 10) & 15U;
    if (!speed || speed > 3 || (*reg & PORT_CONNECT_CHANGE)) {
        return 0;
    }
    *reg = PORT_POWER | (*reg & PORT_CHANGE);
    const unsigned slot = command(h, 9, 0, h->slot_type[port], 0);
    if (!slot || h->devices[slot].slot) {
        h->failed = true;
        return 0;
    }
    struct xhci_device *d = h->devices + slot;
    *d = (struct xhci_device){
        .port = port, .slot = slot, .speed = speed,
        .control = ring(h, base(slot) + 2U), .in = ring(h, base(slot) + 3U)
    };
    uint32_t *context = input_context(h, d, 3);
    context[0] = (1U << 27) | (speed << 20);
    context[1] = port << 16;
    set_pipe(context + h->stride, 4, speed == 3 ? 64 : 8, 0, &d->control);
    uint64_t *dcbaa = page(h, 0);
    dcbaa[slot] = bus(h, base(slot));
    if (command(h, 11, slot, 0, bus(h, base(slot) + 1U))) {
        return d;
    }
    (void)xhci_disable(h, d);
    return 0;
}

bool xhci_disable(struct xhci *h, struct xhci_device *d) {
    d->live = false;
    if (h->failed || !command(h, 10, d->slot, 0, 0)) {
        h->failed = true;
        return false;
    }
    /* Disable Slot completion fences outstanding transfer DMA. */
    uint64_t *dcbaa = page(h, 0);
    dcbaa[d->slot] = 0;
    memset(page(h, base(d->slot)), 0, 5U * SCENE_PAGE_SIZE);
    *d = (struct xhci_device){0};
    return true;
}

bool xhci_packet(struct xhci *h, struct xhci_device *d, unsigned size) {
    if (d->speed != 1 || size == 8) {
        return size == (d->speed == 3 ? 64U : 8U);
    }
    if (size != 16 && size != 32 && size != 64) {
        return false;
    }
    uint32_t *context = input_context(h, d, 2);
    context[h->stride + 1U] = size << 16;
    return command(h, 13, d->slot, 0, bus(h, base(d->slot) + 1U)) != 0;
}

bool xhci_configure(struct xhci *h, struct xhci_device *d,
        unsigned endpoint, unsigned packet, unsigned interval) {
    if (endpoint < 3 || endpoint > 31 || !(endpoint & 1U) || !packet || packet > 64 || !interval) {
        return false;
    }
    if (d->speed == 3) {
        if (interval > 16) {
            return false;
        }
        --interval;
    } else {
        /* Floor to a power of two in microframes for low/full speed. */
        unsigned exponent = 3;
        while (interval > 1) {
            ++exponent;
            interval >>= 1;
        }
        interval = exponent;
    }
    uint32_t *context = input_context(h, d, 1U | (1U << endpoint));
    const uint32_t *output = page(h, base(d->slot));
    context[0] = (output[0] & 0x07ffffffU) | (endpoint << 27);
    context[1] = output[1];
    set_pipe(context + h->stride * endpoint, 7, packet, interval, &d->in);
    if (!command(h, 12, d->slot, 0, bus(h, base(d->slot) + 1U))) {
        return false;
    }
    d->endpoint = endpoint;
    d->packet = packet;
    return true;
}
