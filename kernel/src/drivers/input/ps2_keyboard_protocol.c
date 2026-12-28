#include "ps2_keyboard_protocol.h"

#define LED_COMMAND 0xedU
#define LED_ACK 0xfaU
#define LED_RESEND 0xfeU
#define LED_TIMEOUT_TICKS 10U

static enum scene_key_code decode_standard(uint8_t code) {
    switch (code) {
        case 0x01: return SCENE_KEY_ESCAPE;
        case 0x02: return SCENE_KEY_1;
        case 0x03: return SCENE_KEY_2;
        case 0x04: return SCENE_KEY_3;
        case 0x05: return SCENE_KEY_4;
        case 0x06: return SCENE_KEY_5;
        case 0x07: return SCENE_KEY_6;
        case 0x08: return SCENE_KEY_7;
        case 0x09: return SCENE_KEY_8;
        case 0x0a: return SCENE_KEY_9;
        case 0x0b: return SCENE_KEY_0;
        case 0x0c: return SCENE_KEY_MINUS;
        case 0x0d: return SCENE_KEY_EQUAL;
        case 0x0e: return SCENE_KEY_BACKSPACE;
        case 0x0f: return SCENE_KEY_TAB;
        case 0x10: return SCENE_KEY_Q;
        case 0x11: return SCENE_KEY_W;
        case 0x12: return SCENE_KEY_E;
        case 0x13: return SCENE_KEY_R;
        case 0x14: return SCENE_KEY_T;
        case 0x15: return SCENE_KEY_Y;
        case 0x16: return SCENE_KEY_U;
        case 0x17: return SCENE_KEY_I;
        case 0x18: return SCENE_KEY_O;
        case 0x19: return SCENE_KEY_P;
        case 0x1a: return SCENE_KEY_LEFT_BRACKET;
        case 0x1b: return SCENE_KEY_RIGHT_BRACKET;
        case 0x1c: return SCENE_KEY_ENTER;
        case 0x1d: return SCENE_KEY_LEFT_CONTROL;
        case 0x1e: return SCENE_KEY_A;
        case 0x1f: return SCENE_KEY_S;
        case 0x20: return SCENE_KEY_D;
        case 0x21: return SCENE_KEY_F;
        case 0x22: return SCENE_KEY_G;
        case 0x23: return SCENE_KEY_H;
        case 0x24: return SCENE_KEY_J;
        case 0x25: return SCENE_KEY_K;
        case 0x26: return SCENE_KEY_L;
        case 0x27: return SCENE_KEY_SEMICOLON;
        case 0x28: return SCENE_KEY_APOSTROPHE;
        case 0x29: return SCENE_KEY_GRAVE;
        case 0x2a: return SCENE_KEY_LEFT_SHIFT;
        case 0x2b: return SCENE_KEY_BACKSLASH;
        case 0x2c: return SCENE_KEY_Z;
        case 0x2d: return SCENE_KEY_X;
        case 0x2e: return SCENE_KEY_C;
        case 0x2f: return SCENE_KEY_V;
        case 0x30: return SCENE_KEY_B;
        case 0x31: return SCENE_KEY_N;
        case 0x32: return SCENE_KEY_M;
        case 0x33: return SCENE_KEY_COMMA;
        case 0x34: return SCENE_KEY_PERIOD;
        case 0x35: return SCENE_KEY_SLASH;
        case 0x36: return SCENE_KEY_RIGHT_SHIFT;
        case 0x37: return SCENE_KEY_KP_MULTIPLY;
        case 0x38: return SCENE_KEY_LEFT_ALT;
        case 0x39: return SCENE_KEY_SPACE;
        case 0x3a: return SCENE_KEY_CAPS_LOCK;
        case 0x3b: return SCENE_KEY_F1;
        case 0x3c: return SCENE_KEY_F2;
        case 0x3d: return SCENE_KEY_F3;
        case 0x3e: return SCENE_KEY_F4;
        case 0x3f: return SCENE_KEY_F5;
        case 0x40: return SCENE_KEY_F6;
        case 0x41: return SCENE_KEY_F7;
        case 0x42: return SCENE_KEY_F8;
        case 0x43: return SCENE_KEY_F9;
        case 0x44: return SCENE_KEY_F10;
        case 0x45: return SCENE_KEY_NUM_LOCK;
        case 0x46: return SCENE_KEY_SCROLL_LOCK;
        case 0x47: return SCENE_KEY_KP_7;
        case 0x48: return SCENE_KEY_KP_8;
        case 0x49: return SCENE_KEY_KP_9;
        case 0x4a: return SCENE_KEY_KP_SUBTRACT;
        case 0x4b: return SCENE_KEY_KP_4;
        case 0x4c: return SCENE_KEY_KP_5;
        case 0x4d: return SCENE_KEY_KP_6;
        case 0x4e: return SCENE_KEY_KP_ADD;
        case 0x4f: return SCENE_KEY_KP_1;
        case 0x50: return SCENE_KEY_KP_2;
        case 0x51: return SCENE_KEY_KP_3;
        case 0x52: return SCENE_KEY_KP_0;
        case 0x53: return SCENE_KEY_KP_DECIMAL;
        case 0x54: return SCENE_KEY_PRINT_SCREEN;
        case 0x56: return SCENE_KEY_ISO_102;
        case 0x57: return SCENE_KEY_F11;
        case 0x58: return SCENE_KEY_F12;
        default: return SCENE_KEY_UNKNOWN;
    }
}

static enum scene_key_code decode_extended(uint8_t code) {
    switch (code) {
        case 0x1c: return SCENE_KEY_KP_ENTER;
        case 0x1d: return SCENE_KEY_RIGHT_CONTROL;
        case 0x35: return SCENE_KEY_KP_DIVIDE;
        case 0x37: return SCENE_KEY_PRINT_SCREEN;
        case 0x46: return SCENE_KEY_PAUSE;
        case 0x38: return SCENE_KEY_RIGHT_ALT;
        case 0x47: return SCENE_KEY_HOME;
        case 0x48: return SCENE_KEY_UP;
        case 0x49: return SCENE_KEY_PAGE_UP;
        case 0x4b: return SCENE_KEY_LEFT;
        case 0x4d: return SCENE_KEY_RIGHT;
        case 0x4f: return SCENE_KEY_END;
        case 0x50: return SCENE_KEY_DOWN;
        case 0x51: return SCENE_KEY_PAGE_DOWN;
        case 0x52: return SCENE_KEY_INSERT;
        case 0x53: return SCENE_KEY_DELETE;
        default: return SCENE_KEY_UNKNOWN;
    }
}

static uint8_t modifiers(const struct scene_ps2_key_decoder *decoder) {
    const bool *down = decoder->down;
    uint8_t value = 0;
    if (down[SCENE_KEY_LEFT_SHIFT] || down[SCENE_KEY_RIGHT_SHIFT]) {
        value |= SCENE_KEY_MODIFIER_SHIFT;
    }
    if (down[SCENE_KEY_LEFT_CONTROL] || down[SCENE_KEY_RIGHT_CONTROL]) {
        value |= SCENE_KEY_MODIFIER_CONTROL;
    }
    if (down[SCENE_KEY_LEFT_ALT] || down[SCENE_KEY_RIGHT_ALT]) {
        value |= SCENE_KEY_MODIFIER_ALT;
    }
    if (down[SCENE_KEY_RIGHT_ALT] && !down[SCENE_KEY_LEFT_ALT]) {
        value |= SCENE_KEY_MODIFIER_ALTGR;
    }
    if (decoder->locks & LED_CAPS) {
        value |= SCENE_KEY_MODIFIER_CAPS_LOCK;
    }
    if (decoder->locks & LED_NUM) {
        value |= SCENE_KEY_MODIFIER_NUM_LOCK;
    }
    if (decoder->locks & LED_SCROLL) {
        value |= SCENE_KEY_MODIFIER_SCROLL_LOCK;
    }
    return value;
}

size_t scene_ps2_decode_key(struct scene_ps2_key_decoder *decoder, uint8_t byte,
    struct scene_key_event events[2]) {
    static const uint8_t pause[] = {0xe1, 0x1d, 0x45, 0xe1, 0x9d, 0xc5};
    if (decoder->pause) {
        if (byte == pause[decoder->pause]) {
            if (++decoder->pause < sizeof(pause)) {
                return 0;
            }
            decoder->pause = 0;
            events[0] = (struct scene_key_event){
                .code = SCENE_KEY_PAUSE, .modifiers = modifiers(decoder), .pressed = true
            };
            events[1] = events[0];
            events[1].pressed = false;
            return 2;
        }
        /* Discard the partial prefix and reconsider the unrelated byte. */
        decoder->pause = 0;
    }
    if (byte == 0xe1U || byte == 0xe0U) {
        decoder->extended = byte == 0xe0U;
        decoder->pause = byte == 0xe1U ? 1U : 0U;
        return 0;
    }
    const bool pressed = (byte & 0x80U) == 0;
    const uint8_t make = byte & 0x7fU;
    /* Print Screen uses E0 37/E0 B7, possibly surrounded by E0 2A/E0 AA.
     * These fake shifts must never touch the physical Shift state. */
    const enum scene_key_code code = decoder->extended
        ? decode_extended(make) : decode_standard(make);
    decoder->extended = false;
    if (code == SCENE_KEY_UNKNOWN) {
        return 0;
    }
    const bool repeat = pressed && decoder->down[code];
    decoder->down[code] = pressed;
    if (pressed && !repeat) {
        if (code == SCENE_KEY_CAPS_LOCK) {
            decoder->locks ^= LED_CAPS;
        } else if (code == SCENE_KEY_NUM_LOCK) {
            decoder->locks ^= LED_NUM;
        } else if (code == SCENE_KEY_SCROLL_LOCK) {
            decoder->locks ^= LED_SCROLL;
        }
    }
    events[0] = (struct scene_key_event){
        .code = code, .modifiers = modifiers(decoder), .pressed = pressed, .repeat = repeat
    };
    return 1;
}

/* A runtime command never polls the output port. Only IRQ1 consumes bytes.
 * Freeze the mask across both ACKs. A newer request follows the final ACK. */
void scene_ps2_led_step(struct scene_ps2_led_state *s, uint8_t desired, uint64_t tick,
    bool (*write)(uint8_t value)) {
    if (s->phase == LED_IDLE) {
        if (desired == s->acknowledged) {
            return;
        }
        s->in_flight = desired;
        s->attempts = 0;
        s->phase = LED_SEND_COMMAND;
        s->started = tick;
    }
    if (s->phase == LED_FAILED || tick - s->started >= LED_TIMEOUT_TICKS) {
        /* A lost ACK leaves the device's command phase ambiguous. Stop
         * issuing writes until reinitialization, but keep decoding input. */
        s->phase = LED_FAILED;
        return;
    }
    const bool command = s->phase == LED_SEND_COMMAND;
    if ((command || s->phase == LED_SEND_MASK) && write(command ? LED_COMMAND : s->in_flight)) {
        ++s->attempts;
        s->started = tick;
        s->phase = command ? LED_WAIT_COMMAND : LED_WAIT_MASK;
    }
}

bool scene_ps2_led_reply(struct scene_ps2_led_state *s, uint8_t byte, uint64_t tick) {
    if (byte != LED_ACK && byte != LED_RESEND) {
        return false;
    }
    const bool command = s->phase == LED_WAIT_COMMAND;
    if (!command && s->phase != LED_WAIT_MASK) {
        return true;
    }
    s->started = tick;
    if (byte == LED_RESEND) {
        s->phase = s->attempts >= 3U ? LED_FAILED : command ? LED_SEND_COMMAND : LED_SEND_MASK;
    } else if (command) {
        s->attempts = 0;
        s->phase = LED_SEND_MASK;
    } else {
        s->acknowledged = s->in_flight;
        s->phase = LED_IDLE;
    }
    return true;
}
