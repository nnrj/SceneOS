#include "ps2_keyboard.h"

#include "../drivers/input/ps2_keyboard_protocol.h"

#include <scene/clock.h>
#include <scene/keymap.h>
#include <scene/log.h>
#include <scene/ps2_keyboard.h>

static uint8_t last_byte;
static bool write_ready;

static bool record_byte(uint8_t value) {
    if (!write_ready) {
        return false;
    }
    last_byte = value;
    return true;
}

static bool verify_commands(void) {
    struct scene_ps2_led_state s = {0};
    scene_ps2_led_step(&s, LED_CAPS, 0, record_byte);
    if (s.phase != LED_SEND_COMMAND || s.attempts) {
        return false;
    }
    write_ready = true;
    scene_ps2_led_step(&s, LED_CAPS, 1, record_byte);
    if (last_byte != 0xedU || s.phase != LED_WAIT_COMMAND ||
        scene_ps2_led_reply(&s, 0x1e, 2) || !scene_ps2_led_reply(&s, 0xfe, 2)) {
        return false;
    }
    scene_ps2_led_step(&s, LED_NUM, 3, record_byte);
    if (last_byte != 0xedU || s.attempts != 2 || !scene_ps2_led_reply(&s, 0xfa, 4)) {
        return false;
    }
    scene_ps2_led_step(&s, LED_NUM, 5, record_byte);
    if (last_byte != LED_CAPS || !scene_ps2_led_reply(&s, 0xfe, 6)) {
        return false;
    }
    scene_ps2_led_step(&s, LED_NUM, 6, record_byte);
    if (last_byte != LED_CAPS || !scene_ps2_led_reply(&s, 0xfa, 7) ||
        s.acknowledged != LED_CAPS || s.phase != LED_IDLE) {
        return false;
    }
    for (unsigned i = 0; i < 3U; ++i) {
        scene_ps2_led_step(&s, LED_NUM, 8, record_byte);
        if (s.phase != LED_WAIT_COMMAND || !scene_ps2_led_reply(&s, 0xfe, 8)) {
            return false;
        }
    }
    if (s.phase != LED_FAILED || s.acknowledged != LED_CAPS) {
        return false;
    }
    s = (struct scene_ps2_led_state){0};
    struct scene_ps2_key_decoder decoder = {0};
    struct scene_key_event key[2];
    scene_ps2_led_step(&s, LED_NUM, 0, record_byte);
    if (scene_ps2_decode_key(&decoder, 0xe0, key) || !scene_ps2_led_reply(&s, 0xfa, 1) ||
        scene_ps2_led_reply(&s, 0x48, 1) || scene_ps2_decode_key(&decoder, 0x48, key) != 1U ||
        key[0].code != SCENE_KEY_UP || !key[0].pressed || s.phase != LED_SEND_MASK) {
        return false;
    }
    s = (struct scene_ps2_led_state){0};
    scene_ps2_led_step(&s, LED_NUM, UINT64_MAX - 4U, record_byte);
    scene_ps2_led_step(&s, LED_NUM, 6, record_byte);
    return s.phase == LED_FAILED && !scene_ps2_led_reply(&s, 0xe0, 6);
}

static bool verify_special(void) {
    struct scene_ps2_key_decoder d = {0};
    struct scene_key_event out[2];
    static const uint8_t super[] = {0x5b, 0x5c, 0xdb, 0xdc, 0x5d, 0xdd};
    static const enum scene_key_code codes[] = {
        SCENE_KEY_LEFT_SUPER, SCENE_KEY_RIGHT_SUPER, SCENE_KEY_LEFT_SUPER,
        SCENE_KEY_RIGHT_SUPER, SCENE_KEY_MENU, SCENE_KEY_MENU
    };
    for (size_t i = 0; i < sizeof(super); ++i) {
        if (scene_ps2_decode_key(&d, 0xe0, out) || scene_ps2_decode_key(&d, super[i], out) != 1 ||
                out[0].code != codes[i] || out[0].pressed != (super[i] < 128) ||
                out[0].modifiers != (i < 3 ? SCENE_KEY_MODIFIER_SUPER : 0)) {
            return false;
        }
    }
    static const uint8_t interrupted[] = {0xe1, 0x1d, 0x1e};
    for (size_t i = 0; i < sizeof(interrupted); ++i) {
        if (scene_ps2_decode_key(&d, interrupted[i], out) != (i == 2U ? 1U : 0U)) {
            return false;
        }
    }
    if (out[0].code != SCENE_KEY_A || out[0].modifiers ||
        scene_ps2_decode_key(&d, 0x3a, out) != 1 || out[0].repeat ||
        scene_ps2_decode_key(&d, 0x3a, out) != 1 || !out[0].repeat || d.keys.locks != LED_CAPS ||
        scene_ps2_decode_key(&d, 0x2a, out) != 1) {
        return false;
    }
    static const uint8_t print[] = {0xe0, 0x2a, 0xe0, 0x37, 0xe0, 0xb7, 0xe0, 0xaa};
    for (size_t i = 0; i < sizeof(print); ++i) {
        const size_t n = scene_ps2_decode_key(&d, print[i], out);
        if (n != (i == 3U || i == 5U ? 1U : 0U) ||
            (n && (out[0].code != SCENE_KEY_PRINT_SCREEN || out[0].pressed != (i == 3U)))) {
            return false;
        }
    }
    const uint32_t both = SCENE_KEY_MODIFIER_NUM_LOCK | SCENE_KEY_MODIFIER_SHIFT;
    return d.keys.down[SCENE_KEY_LEFT_SHIFT] &&
        scene_key_action(SCENE_KEY_KP_7, 0) == SCENE_KEY_HOME &&
        scene_key_action(SCENE_KEY_KP_7, both) == SCENE_KEY_HOME &&
        scene_key_action(SCENE_KEY_KP_ENTER, 0) == SCENE_KEY_ENTER &&
        scene_key_symbol(SCENE_KEYBOARD_LAYOUT_US, SCENE_KEY_KP_7, both) == 0 &&
        scene_key_symbol(SCENE_KEYBOARD_LAYOUT_DE, SCENE_KEY_KP_DECIMAL,
            SCENE_KEY_MODIFIER_NUM_LOCK) == ',' &&
        scene_key_symbol(SCENE_KEYBOARD_LAYOUT_US, SCENE_KEY_A,
            SCENE_KEY_MODIFIER_NUM_LOCK | SCENE_KEY_MODIFIER_SCROLL_LOCK) == 'a';
}

struct step {
    enum scene_key_code code;
    uint8_t modifiers;
    uint8_t mask;
    uint32_t symbol;
};

static bool verify_step(const struct step *step, size_t index) {
    scene_log_u64("Waiting for keyboard step: ", index);
    const uint64_t start = scene_clock_monotonic_ns();
    size_t count = 0;
    while (scene_clock_monotonic_ns() - start < UINT64_C(2000000000)) {
        scene_ps2_keyboard_service();
        struct scene_input_event e;
        while (scene_input_pop(&e)) {
            if (count >= 2U || e.type != SCENE_INPUT_EVENT_KEY || e.key.code != step->code ||
                e.key.modifiers != step->modifiers || e.key.pressed != (count == 0) ||
                e.key.repeat || scene_key_symbol(SCENE_KEYBOARD_LAYOUT_US, e.key.code,
                    e.key.modifiers) != step->symbol) {
                scene_log_u64("Unexpected keyboard step: ", index);
                scene_log_u64("Observed key: ", e.key.code);
                scene_log_u64("Observed modifiers: ", e.key.modifiers);
                return false;
            }
            if (index == 0 && count == 0) {
                scene_log_u64("Injected input sequence: ", e.sequence);
                scene_log_u64("Injected key code: ", e.key.code);
            }
            ++count;
        }
        uint8_t mask;
        if (count == 2U && scene_ps2_keyboard_leds(&mask)) {
            return mask == step->mask;
        }
    }
    return false;
}

bool scene_ps2_keyboard_self_test(void) {
    const uint8_t caps = SCENE_KEY_MODIFIER_CAPS_LOCK;
    const uint8_t num = SCENE_KEY_MODIFIER_NUM_LOCK;
    const uint8_t scroll = SCENE_KEY_MODIFIER_SCROLL_LOCK;
    const struct step steps[] = {
        {SCENE_KEY_A, 0, 0, 'a'},
        {SCENE_KEY_PAUSE, 0, 0, 0},
        {SCENE_KEY_PRINT_SCREEN, 0, 0, 0},
        {SCENE_KEY_CAPS_LOCK, caps, 4, 0},
        {SCENE_KEY_A, caps, 4, 'A'},
        {SCENE_KEY_NUM_LOCK, caps | num, 6, 0},
        {SCENE_KEY_KP_7, caps | num, 6, '7'},
        {SCENE_KEY_SCROLL_LOCK, caps | num | scroll, 7, 0},
        {SCENE_KEY_SCROLL_LOCK, caps | num, 6, 0},
        {SCENE_KEY_NUM_LOCK, caps, 4, 0},
        {SCENE_KEY_KP_7, caps, 4, 0},
        {SCENE_KEY_CAPS_LOCK, 0, 0, 0}
    };
    if (!verify_commands() || !verify_special()) {
        return false;
    }
    scene_log_line("PS/2 prefix recovery and LED retry limits: verified");
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        if (!verify_step(&steps[i], i)) {
            return false;
        }
    }
    scene_log_u64("PS/2 scancodes received: ", scene_ps2_keyboard_scancodes());
    scene_log_u64("Input events dropped: ", scene_input_dropped());
    scene_log_line("PS/2 Pause, Print Screen, keypad and LED ACKs: verified");
    return !scene_input_dropped();
}
