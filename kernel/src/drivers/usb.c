#include <scene/clock.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/usb.h>

#include "input/usb_hid.h"
#include "xhci.h"
#include "../core/thread_internal.h"

struct interface {
    uint16_t report_length;
    uint8_t configuration, number, endpoint, packet, interval;
    bool keyboard;
};

struct input {
    struct interface usb;
    struct hid_pointer pointer;
    uint8_t leds;
};

static struct xhci host;
static scene_thread_id worker;
static bool retiring;
static struct input inputs[XHCI_SLOTS + 1];
static struct hid_keyboard keyboard;
static unsigned keys, pointer;
static uint64_t debounce[XHCI_PORTS + 1];
static uint8_t retries[XHCI_PORTS + 1];

static uint16_t word(const uint8_t *p) {
    return (uint16_t)(p[0] | ((unsigned)p[1] << 8));
}

/* One alt-zero HID interface. Reject truncated, overlapping and ambiguous
 * descriptors before configuring an endpoint or issuing a class request. */
static bool describe(struct interface *out, const uint8_t *data, unsigned length) {
    if (length < 9 || data[0] != 9 || data[1] != 2 || word(data + 2) != length ||
        data[4] != 1 || !data[5]) {
        return false;
    }
    struct interface usb = {.configuration = data[5]};
    bool found = false;
    for (unsigned pos = 9; pos < length;) {
        const uint8_t *p = data + pos;
        const unsigned n = p[0];
        if (n < 2 || n > length - pos) {
            return false;
        }
        if (p[1] == 4) {
            if (found || n < 9 || p[3] || p[4] != 1 || p[5] != 3 ||
                (p[6] == 1 ? (p[7] != 1 && p[7] != 2) : p[6] || p[7])) {
                return false;
            }
            found = true;
            usb.keyboard = p[7] == 1;
            usb.number = p[2];
        } else if (p[1] == 0x21) {
            if (!found || usb.report_length || n < 9 || p[5] != 1 || p[6] != 0x22) {
                return false;
            }
            usb.report_length = word(p + 7);
            if (!usb.report_length || usb.report_length > USB_DESCRIPTOR_LIMIT) {
                return false;
            }
        } else if (p[1] == 5) {
            if (!found || usb.endpoint || n < 7 || (p[2] & 0xf0U) != 0x80 || !(p[2] & 15U) ||
                p[3] != 3 || !word(p + 4) || word(p + 4) > 64 || !p[6]) {
                return false;
            }
            usb.endpoint = (uint8_t)((p[2] & 15U) * 2U + 1U);
            usb.packet = p[4];
            usb.interval = p[6];
        } else {
            return false;
        }
        pos += n;
    }
    if (!usb.endpoint || !usb.report_length || (usb.keyboard && usb.packet < 8)) {
        return false;
    }
    *out = usb;
    return true;
}

static bool descriptors(struct xhci_device *d, struct input *in) {
    uint8_t bytes[USB_DESCRIPTOR_LIMIT];
    if (!xhci_control(&host, d, 0x80, 6, 0x100, 0, bytes, 8) ||
        bytes[0] != 18 || bytes[1] != 1 || !xhci_packet(&host, d, bytes[7]) ||
        !xhci_control(&host, d, 0x80, 6, 0x100, 0, bytes, 18) ||
        bytes[0] != 18 || bytes[1] != 1 || !bytes[17] ||
        !xhci_control(&host, d, 0x80, 6, 0x200, 0, bytes, 9)) {
        return false;
    }
    const uint16_t size = word(bytes + 2);
    struct interface *u = &in->usb;
    if (size < 9 || size > sizeof(bytes) ||
        !xhci_control(&host, d, 0x80, 6, 0x200, 0, bytes, size) ||
        !describe(u, bytes, size) || (u->keyboard ? keys : pointer) ||
        (d->speed == 2 && u->packet > 8) ||
        !xhci_configure(&host, d, u->endpoint, u->packet, u->interval) ||
        !xhci_control(&host, d, 0, 9, u->configuration, 0, 0, 0)) {
        return false;
    }
    if (u->keyboard) {
        if (!xhci_control(&host, d, 0x21, 11, 0, u->number, 0, 0) ||
            !xhci_control(&host, d, 0x21, 10, 0, u->number, 0, 0)) {
            return false;
        }
        in->leds = UINT8_MAX;
        keys = d->slot;
        scene_log_u64("USB HID keyboard port: ", d->port);
    } else {
        if (!xhci_control(&host, d, 0x81, 6, 0x2200, u->number, bytes, u->report_length) ||
            !hid_pointer_parse(&in->pointer, bytes, u->report_length) || in->pointer.bytes > u->packet) {
            return false;
        }
        pointer = d->slot;
        scene_log_u64(in->pointer.x.relative ? "USB HID mouse port: " :
            "USB HID absolute pointer port: ", d->port);
    }
    d->live = true;
    xhci_interrupt_in(&host, d);
    return true;
}

void usb_report(struct xhci_device *d, const uint8_t *data, size_t length) {
    if (d->slot == keys) {
        (void)hid_keyboard_decode(&keyboard, data, length, scene_clock_monotonic_ns());
    } else if (d->slot == pointer) {
        struct scene_pointer_event event;
        if (hid_pointer_decode(&inputs[pointer].pointer, data, length, &event)) {
            (void)scene_input_push_pointer(&event);
        }
    }
}

static void detach(struct xhci_device *d) {
    if (d->slot == keys) {
        const uint8_t released[8] = {0};
        (void)hid_keyboard_decode(&keyboard, released, sizeof(released), 0);
        keys = 0;
    } else if (d->slot == pointer) {
        const struct scene_pointer_event release = {.changed_buttons = inputs[pointer].pointer.previous};
        if (release.changed_buttons) {
            (void)scene_input_push_pointer(&release);
        }
        pointer = 0;
    }
    inputs[d->slot] = (struct input){0};
    scene_log_u64("USB detached port: ", d->port);
}

static void scan(bool initial) {
    host.changed = false;
    for (unsigned port = 1; !host.failed && port <= host.ports; ++port) {
        if (!host.usb2[port]) {
            continue;
        }
        bool changed;
        const bool attached = xhci_connected(&host, port, &changed);
        if (initial || changed || !attached) {
            retries[port] = 0;
        }
        bool active = false;
        for (unsigned slot = 1; slot <= host.slots; ++slot) {
            struct xhci_device *d = host.devices + slot;
            if (d->port != port) {
                continue;
            }
            if (!attached || changed || d->failed) {
                if (attached && !changed && d->failed && retries[port] < 2) {
                    ++retries[port];
                    debounce[port] = scene_clock_monotonic_ns() + UINT64_C(100000000);
                }
                detach(d);
                if (!xhci_disable(&host, d)) {
                    return;
                }
            } else {
                active = true;
            }
        }
        if (!attached || active) {
            debounce[port] = 0;
            continue;
        }
        const uint64_t now = scene_clock_monotonic_ns();
        if (initial || changed) {
            debounce[port] = now + UINT64_C(100000000);
        }
        if (!debounce[port] || now < debounce[port]) {
            continue;
        }
        debounce[port] = 0;
        struct xhci_device *d = xhci_address(&host, port);
        if (!d || !descriptors(d, inputs + d->slot)) {
            scene_log_u64("USB unsupported or failed port: ", port);
            if (d) {
                inputs[d->slot] = (struct input){0};
                (void)xhci_disable(&host, d);
            }
        }
    }
}

static void service(void *context) {
    (void)context;
    scan(true);
    uint64_t last_scan = 0;
    bool announced = false;
    while (!host.failed) {
        const uint64_t now = scene_clock_monotonic_ns();
        if (host.changed || now - last_scan >= UINT64_C(25000000)) {
            scan(false);
            last_scan = now;
        }
        if (keys && !host.failed && !host.devices[keys].failed) {
            hid_keyboard_tick(&keyboard, now);
            struct input *in = inputs + keys;
            uint8_t mask = hid_leds(&keyboard);
            if (mask != in->leds) {
                if (xhci_control(&host, host.devices + keys, 0x21, 9, 0x200, in->usb.number, &mask, 1)) {
                    in->leds = mask;
                    scene_log_u64("USB keyboard LED state: ", mask);
                } else {
                    host.devices[keys].failed = true;
                    host.changed = true;
                }
            }
        }
        if (!announced && keys && pointer && !host.failed &&
            !host.devices[keys].failed && !host.devices[pointer].failed) {
            scene_log_u64("USB input online, MSI-X interrupts: ",
                __atomic_load_n(&host.interrupts, __ATOMIC_RELAXED));
            announced = true;
        } else if (!keys || !pointer) {
            announced = false;
        }
        xhci_poll(&host, now + (host.msix ? UINT64_C(10000000) : UINT64_C(1000000)));
    }
    scene_log_line("USB input controller failed");
    if (keys) {
        detach(host.devices + keys);
    }
    if (pointer) {
        detach(host.devices + pointer);
    }
    if (!xhci_stop(&host)) {
        scene_log_line("USB retained controller DMA after failed reset");
    }
    retiring = true;
}

void scene_usb_collect(void) {
    if (retiring && worker && scene_thread_reap(worker)) {
        retiring = false;
        worker = 0;
    }
}

bool scene_usb_start(void) {
    if (!scene_thread_bootstrap() || worker || host.owner) {
        return false;
    }
    const struct scene_pci_function *pci = scene_pci_find(12, 3, 48, 0);
    if (!pci) {
        return false;
    }
    memset(debounce, 0, sizeof(debounce));
    memset(retries, 0, sizeof(retries));
    if (!xhci_start(&host, pci) ||
            !scene_thread_create_with_priority(service, 0, SCENE_THREAD_PRIORITY_HIGH, &worker)) {
        if (!xhci_stop(&host)) {
            scene_log_line("USB retained controller DMA after failed start");
        }
        return false;
    }
    scene_log_line(host.msix ? "xHCI: MSI-X ready" : "xHCI: polling ready");
    return true;
}
