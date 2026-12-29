#include "ps2_mouse.h"
#include "../drivers/input/ps2_mouse_protocol.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/ps2_controller.h>
#include <scene/ps2_mouse.h>

/* The script alternates ACKed commands and explicit reads (bit 8 set).
 * Inject a failure at every point, including the second ID read. */
struct scripted_mouse {
    const uint16_t *script;
    size_t length;
    size_t position;
    size_t fail_at;
    bool mismatch;
};

static bool scripted_command(void *context, uint8_t value) {
    struct scripted_mouse *mouse = context;
    const size_t pos = mouse->position++;
    if (pos >= mouse->length || mouse->script[pos] != value) {
        mouse->mismatch = true;
        return false;
    }
    return pos != mouse->fail_at;
}

static bool scripted_read(void *context, uint8_t *value) {
    struct scripted_mouse *mouse = context;
    const size_t pos = mouse->position++;
    if (pos >= mouse->length || mouse->script[pos] < 256U) {
        mouse->mismatch = true;
        return false;
    }
    if (pos == mouse->fail_at) {
        return false;
    }
    *value = (uint8_t)mouse->script[pos];
    return true;
}

static bool verify_negotiation(void) {
    const uint8_t ids[] = {0, 3, 4, 255};
    for (size_t mode = 0; mode < 3U; ++mode) {
        for (size_t a = 0; a < sizeof(ids); ++a) {
            for (size_t b = 0; b < sizeof(ids); ++b) {
                const uint16_t probe[] = {
                    0xf6, 0xf3, 200, 0xf3, 100, 0xf3, 80, 0xf2, 256U + ids[a],
                    0xf3, 200, 0xf3, 200, 0xf3, 80, 0xf2, 256U + ids[b]
                };
                const uint16_t basic[] = {0xf6, 0xf2, 256U + ids[a]};
                const bool second = mode == 2U && ids[a] == 3U;
                const size_t count = mode == 0 ? 3U : second ? 17U : 9U;
                const uint8_t expected = second ? ids[b] : ids[a];
                for (size_t failure = 0; failure <= count; ++failure) {
                    struct scripted_mouse mouse = {
                        .script = mode == 0 ? basic : probe,
                        .length = count, .fail_at = failure
                    };
                    const struct scene_ps2_mouse_transport transport = {
                        .command = scripted_command, .read = scripted_read, .context = &mouse
                    };
                    uint8_t result = 0xa5;
                    const bool success = failure == count && expected <= ids[mode];
                    if (scene_ps2_mouse_negotiate(&transport, ids[mode], &result) != success ||
                        mouse.mismatch || result != (success ? expected : 0xa5U) ||
                        mouse.position != (failure < count ? failure + 1U : count)) {
                        return false;
                    }
                }
            }
        }
    }
    uint8_t result = 0xa5;
    const struct scene_ps2_mouse_transport invalid = {0};
    return !scene_ps2_mouse_negotiate(0, 4U, &result) &&
        !scene_ps2_mouse_negotiate(&invalid, 4U, &result) &&
        !scene_ps2_mouse_negotiate(&invalid, 4U, 0) && result == 0xa5U;
}

static bool equal_event(
    const struct scene_pointer_event *left,
    const struct scene_pointer_event *right
) {
    return left->delta_x == right->delta_x && left->delta_y == right->delta_y &&
        left->wheel_delta == right->wheel_delta && left->buttons == right->buttons &&
        left->changed_buttons == right->changed_buttons &&
        left->horizontal_delta == right->horizontal_delta;
}

static bool verify_packet(
    struct scene_ps2_mouse_decoder *decoder,
    const uint8_t bytes[4],
    const struct scene_pointer_event *expected
) {
    const struct scene_pointer_event sentinel = {71, 72, 73, 74, 75, 76, false};
    struct scene_pointer_event result = sentinel;
    for (size_t index = 0; index < decoder->length; ++index) {
        const bool complete = expected != 0 && index + 1U == decoder->length;
        if (scene_ps2_mouse_decode(decoder, bytes[index], &result) != complete ||
            !equal_event(&result, complete ? expected : &sentinel)) {
            return false;
        }
    }
    return decoder->index == 0;
}

static bool verify_decoder(void) {
    for (size_t mode = 0; mode < 2U; ++mode) {
        struct scene_ps2_mouse_decoder decoder;
        const uint8_t id = mode != 0 ? SCENE_PS2_MOUSE_ID_WHEEL : SCENE_PS2_MOUSE_ID_BASIC;
        if (!scene_ps2_mouse_decoder_init(&decoder, id)) {
            return false;
        }
        /* Cover all nine-bit X/Y values, with independent header sign bits. */
        for (int32_t displacement = -256; displacement <= 255; ++displacement) {
            for (size_t axis = 0; axis < 2U; ++axis) {
                uint8_t packet[4] = {0x08, 0, 0, 0};
                struct scene_pointer_event expected = {0};
                packet[axis + 1U] = (uint8_t)displacement;
                if (displacement < 0) {
                    packet[0] |= axis == 0 ? 0x10U : 0x20U;
                }
                if (axis == 0) {
                    expected.delta_x = displacement;
                } else {
                    expected.delta_y = -displacement;
                }
                if (!verify_packet(&decoder, packet, &expected)) {
                    return false;
                }
            }
        }
        if (mode != 0) {
            for (int32_t wheel = -128; wheel <= 127; ++wheel) {
                const uint8_t packet[] = {0x08, 0, 0, (uint8_t)wheel};
                const struct scene_pointer_event expected = {.wheel_delta = -wheel};
                if (!verify_packet(&decoder, packet, &expected)) {
                    return false;
                }
            }
        }
        /* Every button transition, repeated state, and overflow rejection. */
        uint8_t previous = 0;
        for (uint8_t from = 0; from < 8U; ++from) {
            for (uint8_t to = 0; to < 8U; ++to) {
                const uint8_t states[] = {from, to, to};
                for (size_t index = 0; index < sizeof(states); ++index) {
                    const uint8_t buttons = states[index];
                    uint8_t packet[] = {(uint8_t)(0x08U | buttons), 0, 0, 0};
                    const struct scene_pointer_event expected = {
                        .buttons = buttons, .changed_buttons = buttons ^ previous
                    };
                    if (!verify_packet(&decoder, packet, &expected)) {
                        return false;
                    }
                    previous = buttons;
                    packet[0] = (uint8_t)(0xc8U | (buttons ^ 7U));
                    if (!verify_packet(&decoder, packet, 0) || decoder.buttons != buttons) {
                        return false;
                    }
                }
            }
        }
        /* Discard bad leading bytes; a reset drops a partial old-mode packet. */
        struct scene_pointer_event result = {0};
        if (scene_ps2_mouse_decode(&decoder, 0, &result) || decoder.index != 0 ||
            scene_ps2_mouse_decode(&decoder, 0x08, 0) || decoder.index != 0 ||
            scene_ps2_mouse_decode(&decoder, 0x08, &result) || decoder.index != 1U ||
            scene_ps2_mouse_decoder_init(&decoder, 5U) || decoder.index != 1U ||
            !scene_ps2_mouse_decoder_init(&decoder, id) || decoder.index != 0 ||
            decoder.buttons != 0) {
            return false;
        }
        const uint8_t packet[] = {0x38, 0xff, 0xff, 0xff};
        const struct scene_pointer_event expected = {-1, 1, mode != 0 ? 1 : 0, 0, 0, 0, false};
        if (!verify_packet(&decoder, packet, &expected)) {
            return false;
        }
    }
    struct scene_pointer_event result = {0};
    struct scene_ps2_mouse_decoder invalid = {0};
    return !scene_ps2_mouse_decoder_init(0, 0) &&
        !scene_ps2_mouse_decode(0, 0, &result) &&
        !scene_ps2_mouse_decode(&invalid, 0x08, &result);
}

static bool verify_explorer(void) {
    struct scene_ps2_mouse_decoder decoder;
    if (!scene_ps2_mouse_decoder_init(&decoder, SCENE_PS2_MOUSE_ID_EXPLORER)) {
        return false;
    }
    uint8_t previous = 0;
    for (uint8_t from = 0; from < 32U; ++from) {
        for (uint8_t to = 0; to < 32U; ++to) {
            const uint8_t states[] = {from, to, to};
            for (size_t i = 0; i < sizeof(states); ++i) {
                const uint8_t buttons = states[i];
                const uint8_t packet[] = {
                    0x08U | (buttons & 7U), 0, 0, (uint8_t)((buttons & 24U) << 1U)
                };
                const struct scene_pointer_event expected = {
                    .buttons = buttons, .changed_buttons = buttons ^ previous
                };
                if (!verify_packet(&decoder, packet, &expected)) {
                    return false;
                }
                previous = buttons;
            }
        }
    }
    for (unsigned byte = 0; byte < 256U; ++byte) {
        const uint8_t packet[] = {0x0f, 0, 0, (uint8_t)byte};
        struct scene_pointer_event expected = {.buttons = 31U};
        const int32_t short_wheel = (int32_t)(byte & 15U);
        const int32_t long_wheel = (int32_t)(byte & 63U);
        if (byte < 64U) {
            expected.buttons = 7U | ((byte >> 1U) & 24U);
            expected.changed_buttons = expected.buttons ^ previous;
            expected.wheel_delta = short_wheel < 8 ? -short_wheel : 16 - short_wheel;
        } else if (byte < 128U) {
            expected.horizontal_delta = long_wheel < 32 ? -long_wheel : 64 - long_wheel;
        } else if (byte < 192U) {
            expected.wheel_delta = long_wheel < 32 ? -long_wheel : 64 - long_wheel;
        }
        if (!verify_packet(&decoder, packet, byte < 192U ? &expected : 0) ||
            decoder.buttons != expected.buttons) {
            return false;
        }
        previous = expected.buttons;
    }
    return true;
}

static bool verify_injected_pointer(void) {
    /* Keep commands in scenectl.py in sync. The basic path omits wheel steps. */
    static const struct scene_pointer_event steps[] = {
        {12, 7, 0, 0, 0, 0, false},
        {-9, -4, 0, 0, 0, 0, false},
        {0, 0, 0, 1, 1, 0, false},
        {0, 0, 0, 3, 2, 0, false},
        {0, 0, 0, 7, 4, 0, false},
        {0, 0, 0, 0, 7, 0, false},
        {6, -3, 0, 0, 0, 0, false},
        {0, 0, 1, 0, 0, 0, false},
        {0, 0, -1, 0, 0, 0, false},
        {0, 0, 0, 8, 8, 0, false},
        {0, 0, 0, 24, 16, 0, false},
        {0, 0, 0, 24, 0, 1, false},
        {0, 0, 0, 24, 0, -1, false},
        {0, 0, 0, 16, 8, 0, false},
        {0, 0, 0, 0, 16, 0, false}
    };
    const size_t count = scene_ps2_mouse_has_extra_buttons() ? 15U :
        scene_ps2_mouse_has_wheel() ? 9U : 7U;
    uint64_t last_sequence = 0;
    for (size_t step = 0; step < count; ++step) {
        if (scene_input_pending() != 0) {
            return false;
        }
        bool complete = false;
        const uint64_t start = scene_clock_monotonic_ns();
        scene_log_u64("Waiting for mouse protocol step: ", step);
        while (scene_clock_monotonic_ns() - start < UINT64_C(2000000000)) {
            struct scene_input_event input;
            if (scene_input_pop(&input)) {
                if (input.type != SCENE_INPUT_EVENT_POINTER ||
                    input.sequence <= last_sequence ||
                    !equal_event(&input.pointer, &steps[step])) {
                    scene_log_u64("Mouse protocol mismatch step: ", step);
                    scene_log_hex("Pointer X (signed): ", (uint64_t)(int64_t)input.pointer.delta_x);
                    scene_log_hex("Pointer Y (signed): ", (uint64_t)(int64_t)input.pointer.delta_y);
                    scene_log_hex("Pointer wheel (signed): ", (uint64_t)(int64_t)input.pointer.wheel_delta);
                    scene_log_hex("Horizontal (signed): ",
                        (uint64_t)(int64_t)input.pointer.horizontal_delta);
                    scene_log_u64("Pointer buttons: ", input.pointer.buttons);
                    scene_log_u64("Pointer changed buttons: ", input.pointer.changed_buttons);
                    return false;
                }
                last_sequence = input.sequence;
                complete = true;
                break;
            }
        }
        if (!complete) {
            return false;
        }
    }
    scene_log_u64("PS/2 pointer event count: ", count);
    scene_log_u64("PS/2 mouse packets received: ", scene_ps2_mouse_packets());
    scene_log_u64("Input events dropped: ", scene_input_dropped());
    return scene_input_dropped() == 0 && scene_input_pending() == 0;
}

bool scene_ps2_mouse_self_test(void) {
    if (!verify_negotiation()) {
        return false;
    }
    scene_log_line("PS/2 mouse negotiation/fallback failures: verified");
    if (!verify_decoder() || !verify_explorer()) {
        return false;
    }
    scene_log_line("PS/2 mouse packet/sign/button boundaries: verified");
    uint8_t response = 0xa5;
    if (!scene_arch_interrupts_enabled() ||
        scene_ps2_device_command(SCENE_PS2_DEVICE_MOUSE, 0xf6U) ||
        scene_ps2_device_read(SCENE_PS2_DEVICE_MOUSE, &response) || response != 0xa5U) {
        return false;
    }
    scene_log_line("PS/2 runtime polling rejection: verified");
    if (!verify_injected_pointer()) {
        return false;
    }
    if (scene_ps2_mouse_has_extra_buttons()) {
        scene_log_line("PS/2 side buttons and horizontal scroll: verified");
    }
    scene_log_line(scene_ps2_mouse_has_wheel()
        ? "PS/2 wheel/motion/buttons: verified"
        : "PS/2 basic motion/buttons: verified");
    return true;
}
