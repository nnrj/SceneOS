#include "pci.h"
#include "../drivers/xhci.h"
#include "../drivers/input/usb_hid.h"

#include <scene/heap.h>
#include <scene/log.h>
#include <scene/physical.h>
#include <scene/paging.h>

static bool keyboard_checks(void) {
    struct hid_keyboard keys = {0};
    struct scene_input_event event;
    const uint8_t press[] = {2, 0, 4, 4, 5, 0, 0, 0};
    const uint8_t reorder[] = {2, 0, 5, 4, 0, 0, 0, 0};
    const uint8_t rollover[] = {0, 0, 1, 1, 1, 1, 1, 1};
    const uint8_t release[8] = {0};
    if (scene_input_pending() || hid_keyboard_decode(&keys, press, 7, 0) ||
        !hid_keyboard_decode(&keys, press, 8, 0) ||
        !hid_keyboard_decode(&keys, reorder, 8, 0) ||
        hid_keyboard_decode(&keys, rollover, 8, 0) || scene_input_pending() != 3) {
        return false;
    }
    const enum scene_key_code expected[] = {SCENE_KEY_LEFT_SHIFT, SCENE_KEY_A, SCENE_KEY_B};
    for (unsigned i = 0; i < 3; ++i) {
        if (!scene_input_pop(&event) || event.type != SCENE_INPUT_EVENT_KEY ||
            !event.key.pressed || event.key.repeat || event.key.code != expected[i] ||
            event.key.modifiers != SCENE_KEY_MODIFIER_SHIFT) {
            return false;
        }
    }
    hid_keyboard_tick(&keys, 499999999);
    if (scene_input_pop(&event)) {
        return false;
    }
    hid_keyboard_tick(&keys, 500000000);
    if (!scene_input_pop(&event) || !event.key.repeat || event.key.code != SCENE_KEY_B ||
        !hid_keyboard_decode(&keys, release, 8, 600000000)) {
        return false;
    }
    hid_keyboard_tick(&keys, 800000000);
    for (unsigned i = 0; i < 3; ++i) {
        if (!scene_input_pop(&event) || event.key.pressed || event.key.modifiers ||
            event.key.code != expected[i]) {
            return false;
        }
    }
    /* A GUI modifier at either end of the HID modifier byte must persist
     * through release of the other one. The Menu usage never repeats. */
    const uint8_t both[8] = {0x88, 0, 0x65}, right[8] = {0x80, 0, 0x65};
    const enum scene_key_code super[] = {SCENE_KEY_LEFT_SUPER, SCENE_KEY_RIGHT_SUPER,
        SCENE_KEY_MENU, SCENE_KEY_LEFT_SUPER, SCENE_KEY_RIGHT_SUPER, SCENE_KEY_MENU};
    if (!hid_keyboard_decode(&keys, both, 8, 1000000000)) {
        return false;
    }
    hid_keyboard_tick(&keys, 1600000000);
    if (!hid_keyboard_decode(&keys, right, 8, 1700000000) ||
            !hid_keyboard_decode(&keys, release, 8, 1800000000)) {
        return false;
    }
    for (unsigned i = 0; i < 6; ++i) {
        if (!scene_input_pop(&event) || event.type != SCENE_INPUT_EVENT_KEY ||
                event.key.pressed != (i < 3) || event.key.repeat || event.key.code != super[i] ||
                event.key.modifiers != (i < 4 ? SCENE_KEY_MODIFIER_SUPER : 0)) {
            return false;
        }
    }
    return !scene_input_pending();
}

static bool pointer_checks(void) {
    /* One button, seven padding bits, two packed 12-bit absolute axes. */
    uint8_t descriptor[] = {
        5, 1, 9, 2, 0xa1, 1, 5, 9, 9, 1, 0x15, 0, 0x25, 1,
        0x75, 1, 0x95, 1, 0x81, 2, 0x75, 7, 0x81, 1, 5, 1, 9, 0x30, 9, 0x31,
        0x26, 0xff, 15, 0x75, 12, 0x95, 2, 0x81, 2, 0xc0
    };
    struct hid_pointer p = {0};
    for (size_t n = 0; n < sizeof(descriptor); ++n) {
        if (hid_pointer_parse(&p, descriptor, n)) {
            return false;
        }
    }
    struct scene_pointer_event event;
    uint8_t report[] = {1, 0, 0xf0, 0xff};
    if (!hid_pointer_parse(&p, descriptor, sizeof(descriptor)) || p.bytes != 4 ||
        hid_pointer_decode(&p, report, 3, &event) || p.previous ||
        !hid_pointer_decode(&p, report, 4, &event) || !event.absolute || event.delta_x ||
        event.delta_y != UINT16_MAX || event.buttons != 1 || event.changed_buttons != 1) {
        return false;
    }
    descriptor[36] = 255;
    if (hid_pointer_parse(&p, descriptor, sizeof(descriptor))) {
        return false;
    }
    descriptor[36] = 2;
    descriptor[29] = 0x30;
    if (hid_pointer_parse(&p, descriptor, sizeof(descriptor))) {
        return false;
    }
    descriptor[29] = 0x31;
    descriptor[33] = 0x85;
    return !hid_pointer_parse(&p, descriptor, sizeof(descriptor));
}

static bool controller(const struct scene_pci_function *pci, bool msix) {
    static struct xhci h;
    if (!xhci_start(&h, pci) || h.msix != msix || scene_pci_claim(pci)) {
        return false;
    }
    unsigned port = 0;
    for (unsigned p = 1; p <= h.ports; ++p) {
        bool changed;
        if (h.usb2[p] && xhci_connected(&h, p, &changed)) {
            port = p;
            break;
        }
    }
    if (!port) {
        return false;
    }
    /* Wrap all three rings on a full-speed device. Stop with an outstanding
     * interrupt IN, force a stalled control pipe and then re-address. */
    for (unsigned i = 0; i < 33; ++i) {
        struct xhci_device *d = xhci_address(&h, port);
        if (!d || d->speed != 1) {
            return false;
        }
        if (i == 0) {
            uint8_t data[18];
            for (unsigned j = 0; j < 70; ++j) {
                if (!xhci_control(&h, d, 128, 6, 0x100, 0, data, sizeof(data)) ||
                    data[0] != 18 || data[1] != 1 || data[7] != 8) {
                    return false;
                }
            }
            if (!xhci_configure(&h, d, 3, 8, 10) || !xhci_control(&h, d, 0, 9, 1, 0, 0, 0)) {
                return false;
            }
            d->live = true;
            xhci_interrupt_in(&h, d);
        } else if (i == 1) {
            uint8_t buffer[8];
            if (xhci_control(&h, d, 128, 6, 0xff00, 0, buffer, sizeof(buffer)) || h.failed) {
                return false;
            }
        } else if (i == 2) {
            uint8_t buffer[8];
            if (!xhci_control(&h, d, 128, 6, 0x100, 0, buffer, sizeof(buffer)) ||
                buffer[0] != 18 || buffer[1] != 1) {
                return false;
            }
        }
        if (!xhci_disable(&h, d) || d->slot || d->pending) {
            return false;
        }
    }
    return (msix == (__atomic_load_n(&h.interrupts, __ATOMIC_RELAXED) != 0)) &&
        !h.failed && xhci_stop(&h) && !h.owner && !h.dma.cookie;
}

bool scene_test_usb(const struct scene_pci_function *pci, bool msix) {
    if (!pointer_checks() || !keyboard_checks()) {
        scene_log_line("HID parser checks failed");
        return false;
    }
    scene_log_line("HID rollover, repeat, packed axes and descriptor rejection: verified");
    const uint64_t free = scene_physical_free_pages();
    const size_t heap = scene_heap_allocated_bytes();
    const size_t tables = scene_paging_owned_table_count();
    for (unsigned i = 0; i < 2; ++i) {
        if (!controller(pci, msix) || free != scene_physical_free_pages() ||
            heap != scene_heap_allocated_bytes() || tables != scene_paging_owned_table_count()) {
            scene_log_line("xHCI restart or resource reclamation failed");
            return false;
        }
    }
    scene_log_line("xHCI full-speed ring wraps, pending endpoint removal and restart: verified");
    return true;
}
