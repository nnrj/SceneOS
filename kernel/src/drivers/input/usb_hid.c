#include "usb_hid.h"

/* Parse the variable fields, including constant padding, of an unnumbered
 * Generic Desktop mouse application. Never infer a layout from a device ID. */
struct globals {
    uint32_t page, size, count;
    int32_t min, max;
};
struct usages {
    uint32_t codes[32];
    size_t count;
    uint32_t low;
    bool range;
};

static int32_t sign_extend(uint32_t value, unsigned bits) {
    const uint32_t sign = UINT32_C(1) << (bits - 1U);
    return (int32_t)((value ^ sign) - sign);
}

static bool fields(struct hid_pointer *p, const struct globals *g, const struct usages *u,
        uint32_t flags, unsigned *bit) {
    if (!g->size || g->size > 32 || !g->count || g->count > (512U - *bit) / g->size) {
        return false;
    }
    if (flags & 1U) {
        *bit += g->size * g->count;
        return true;
    }
    if (!(flags & 2U) || g->size > 16 || g->min >= g->max ||
        g->min < -(1 << (g->size - 1U)) ||
        g->max >= (1 << (g->size - (g->min < 0 ? 1U : 0U))) || g->count != u->count) {
        return false;
    }
    for (uint32_t i = 0; i < g->count; ++i, *bit += g->size) {
        struct hid_field *f;
        const uint32_t code = u->codes[i];
        const bool relative = (flags & 4U) != 0;
        if (g->page == 9 && code >= 1 && code <= 5) {
            if (g->min || g->max != 1 || relative) {
                return false;
            }
            f = &p->buttons[code - 1U];
        } else if (g->page == 1 && (code == 0x30 || code == 0x31 || code == 0x38)) {
            if ((relative && (g->min >= 0 || g->max <= 0)) || (code == 0x38 && !relative)) {
                return false;
            }
            f = code == 0x30 ? &p->x : code == 0x31 ? &p->y : &p->wheel;
        } else {
            continue;
        }
        if (f->width) {
            return false;
        }
        *f = (struct hid_field){(uint16_t)*bit, (uint8_t)g->size, g->min, g->max, relative};
    }
    return true;
}

bool hid_pointer_parse(struct hid_pointer *out, const uint8_t *data, size_t length) {
    struct hid_pointer p = {0};
    struct globals g = {0}, stack[4];
    struct usages u = {0};
    unsigned depth = 0, bit = 0, saved = 0;
    bool mouse = false;
    for (size_t pos = 0; pos < length;) {
        const uint8_t item = data[pos++];
        unsigned n = item & 3U;
        n = n == 3 ? 4U : n;
        if (item == 0xfe || n > length - pos) {
            return false;
        }
        uint32_t v = 0;
        for (unsigned j = 0; j < n; ++j) {
            v |= (uint32_t)data[pos++] << (8U * j);
        }
        const int32_t signed_value = n ? sign_extend(v, n * 8U) : 0;
        switch (item & 0xfcU) {
            case 0x04: g.page = v; break;
            case 0x14: g.min = signed_value; break;
            case 0x24: g.max = g.min < 0 ? signed_value : (int32_t)v; break;
            case 0x34: case 0x44: case 0x54: case 0x64: break; /* physical units */
            case 0x74: g.size = v; break;
            case 0x94: g.count = v; break;
            case 0xa4:
                if (saved >= 4) {
                    return false;
                }
                stack[saved++] = g;
                break;
            case 0xb4:
                if (!saved) {
                    return false;
                }
                g = stack[--saved];
                break;
            case 0x08:
                if (u.count >= 32 || u.range || v > UINT16_MAX) {
                    return false;
                }
                u.codes[u.count++] = v;
                break;
            case 0x18:
                if (u.range || v > UINT16_MAX) {
                    return false;
                }
                u.low = v;
                u.range = true;
                break;
            case 0x28:
                if (!u.range || v < u.low || v - u.low >= 32 - u.count) {
                    return false;
                }
                for (uint32_t i = u.low; i <= v; ++i) {
                    u.codes[u.count++] = i;
                }
                u.range = false;
                break;
            case 0xa0:
                if (!depth) {
                    if (mouse || v != 1 || g.page != 1 || u.count != 1 || u.codes[0] != 2) {
                        return false;
                    }
                    mouse = true;
                }
                if (depth++ >= 8 || u.range) {
                    return false;
                }
                break;
            case 0xc0:
                if (!depth || n || u.range) {
                    return false;
                }
                --depth;
                break;
            case 0x80:
                if (!depth || u.range || !fields(&p, &g, &u, v, &bit)) {
                    return false;
                }
                break;
            case 0x90: case 0xb0: break; /* output and feature reports */
            default: return false; /* report IDs, long or unknown items */
        }
        if (!(item & 12U)) {
            u = (struct usages){0};
        }
    }
    if (!mouse || depth || saved || u.range || u.count || !p.x.width || !p.y.width ||
        p.x.relative != p.y.relative || !p.buttons[0].width) {
        return false;
    }
    p.bytes = (bit + 7U) / 8U;
    *out = p;
    return true;
}

static bool extract(const struct hid_field *f, const uint8_t *data, int32_t *out) {
    uint32_t value = 0;
    for (unsigned i = 0; i < f->width; ++i) {
        const unsigned bit = f->bit + i;
        value |= ((data[bit / 8U] >> (bit % 8U)) & 1U) << i;
    }
    *out = f->min < 0 ? sign_extend(value, f->width) : (int32_t)value;
    return *out >= f->min && *out <= f->max;
}

static int32_t normalized(const struct hid_field *f, int32_t value) {
    const int32_t range = f->max - f->min;
    return (int32_t)(((int64_t)(value - f->min) * UINT16_MAX + range / 2) / range);
}

bool hid_pointer_decode(struct hid_pointer *p, const uint8_t *data, size_t length,
        struct scene_pointer_event *out) {
    struct scene_pointer_event event = {.absolute = !p->x.relative};
    if (!p->bytes || length < p->bytes || !extract(&p->x, data, &event.delta_x) ||
        !extract(&p->y, data, &event.delta_y) || !extract(&p->wheel, data, &event.wheel_delta)) {
        return false;
    }
    for (unsigned i = 0; i < 5; ++i) {
        int32_t value;
        if (!extract(p->buttons + i, data, &value)) {
            return false;
        }
        if (value) {
            event.buttons |= (uint8_t)(1U << i);
        }
    }
    if (event.absolute) {
        event.delta_x = normalized(&p->x, event.delta_x);
        event.delta_y = normalized(&p->y, event.delta_y);
    }
    event.changed_buttons = p->previous ^ event.buttons;
    p->previous = event.buttons;
    *out = event;
    return true;
}

static enum scene_key_code key(uint8_t usage) {
    static const enum scene_key_code codes[] = {
        [4] = SCENE_KEY_A, SCENE_KEY_B, SCENE_KEY_C, SCENE_KEY_D, SCENE_KEY_E, SCENE_KEY_F,
        SCENE_KEY_G, SCENE_KEY_H, SCENE_KEY_I, SCENE_KEY_J, SCENE_KEY_K, SCENE_KEY_L,
        SCENE_KEY_M, SCENE_KEY_N, SCENE_KEY_O, SCENE_KEY_P, SCENE_KEY_Q, SCENE_KEY_R,
        SCENE_KEY_S, SCENE_KEY_T, SCENE_KEY_U, SCENE_KEY_V, SCENE_KEY_W, SCENE_KEY_X,
        SCENE_KEY_Y, SCENE_KEY_Z,
        [30] = SCENE_KEY_1, SCENE_KEY_2, SCENE_KEY_3, SCENE_KEY_4, SCENE_KEY_5,
        SCENE_KEY_6, SCENE_KEY_7, SCENE_KEY_8, SCENE_KEY_9, SCENE_KEY_0,
        SCENE_KEY_ENTER, SCENE_KEY_ESCAPE, SCENE_KEY_BACKSPACE, SCENE_KEY_TAB, SCENE_KEY_SPACE,
        SCENE_KEY_MINUS, SCENE_KEY_EQUAL, SCENE_KEY_LEFT_BRACKET, SCENE_KEY_RIGHT_BRACKET,
        SCENE_KEY_BACKSLASH, SCENE_KEY_BACKSLASH, SCENE_KEY_SEMICOLON, SCENE_KEY_APOSTROPHE,
        SCENE_KEY_GRAVE, SCENE_KEY_COMMA, SCENE_KEY_PERIOD, SCENE_KEY_SLASH, SCENE_KEY_CAPS_LOCK,
        [58] = SCENE_KEY_F1, SCENE_KEY_F2, SCENE_KEY_F3, SCENE_KEY_F4, SCENE_KEY_F5, SCENE_KEY_F6,
        SCENE_KEY_F7, SCENE_KEY_F8, SCENE_KEY_F9, SCENE_KEY_F10, SCENE_KEY_F11, SCENE_KEY_F12,
        SCENE_KEY_PRINT_SCREEN, SCENE_KEY_SCROLL_LOCK, SCENE_KEY_PAUSE,
        SCENE_KEY_INSERT, SCENE_KEY_HOME, SCENE_KEY_PAGE_UP, SCENE_KEY_DELETE, SCENE_KEY_END,
        SCENE_KEY_PAGE_DOWN, SCENE_KEY_RIGHT, SCENE_KEY_LEFT, SCENE_KEY_DOWN, SCENE_KEY_UP,
        SCENE_KEY_NUM_LOCK, SCENE_KEY_KP_DIVIDE, SCENE_KEY_KP_MULTIPLY, SCENE_KEY_KP_SUBTRACT,
        SCENE_KEY_KP_ADD, SCENE_KEY_KP_ENTER, SCENE_KEY_KP_1, SCENE_KEY_KP_2, SCENE_KEY_KP_3,
        SCENE_KEY_KP_4, SCENE_KEY_KP_5, SCENE_KEY_KP_6, SCENE_KEY_KP_7, SCENE_KEY_KP_8,
        SCENE_KEY_KP_9, SCENE_KEY_KP_0, SCENE_KEY_KP_DECIMAL, SCENE_KEY_ISO_102, SCENE_KEY_MENU
    };
    return usage < sizeof(codes) / sizeof(codes[0]) ? codes[usage] : SCENE_KEY_UNKNOWN;
}

static bool repeatable(enum scene_key_code code) {
    return code != SCENE_KEY_CAPS_LOCK && code != SCENE_KEY_NUM_LOCK &&
        code != SCENE_KEY_SCROLL_LOCK && code != SCENE_KEY_PRINT_SCREEN &&
        code != SCENE_KEY_PAUSE && code != SCENE_KEY_MENU;
}

static void transition(struct hid_keyboard *k, enum scene_key_code code, bool pressed) {
    const struct scene_key_event e = key_transition(&k->state, code, pressed);
    (void)scene_input_push_key(&e);
    if (!pressed && k->repeating == code) {
        k->repeating = SCENE_KEY_UNKNOWN;
    }
}

bool hid_keyboard_decode(struct hid_keyboard *k, const uint8_t *data, size_t length, uint64_t now) {
    static const enum scene_key_code modifiers[8] = {
        SCENE_KEY_LEFT_CONTROL, SCENE_KEY_LEFT_SHIFT, SCENE_KEY_LEFT_ALT, SCENE_KEY_LEFT_SUPER,
        SCENE_KEY_RIGHT_CONTROL, SCENE_KEY_RIGHT_SHIFT, SCENE_KEY_RIGHT_ALT, SCENE_KEY_RIGHT_SUPER
    };
    if (length != 8) {
        return false;
    }
    bool next[SCENE_KEY_COUNT] = {0};
    for (size_t i = 2; i < 8; ++i) {
        if (data[i] && data[i] < 4) {
            return false; /* ErrorRollOver, POSTFail or ErrorUndefined */
        }
        next[key(data[i])] = true;
    }
    for (unsigned i = 0; i < 8; ++i) {
        const enum scene_key_code code = modifiers[i];
        const bool down = (data[0] & (1U << i)) != 0;
        if (code) {
            next[code] = down;
            if (k->state.down[code] != down) {
                transition(k, code, down);
            }
        }
    }
    for (unsigned i = 1; i < SCENE_KEY_COUNT; ++i) {
        if (k->state.down[i] && !next[i]) {
            transition(k, (enum scene_key_code)i, false);
        }
    }
    for (size_t i = 2; i < 8; ++i) {
        const enum scene_key_code code = key(data[i]);
        if (code && !k->state.down[code]) {
            transition(k, code, true);
            if (repeatable(code)) {
                k->repeating = code;
                k->next = now + UINT64_C(500000000);
            }
        }
    }
    return true;
}

void hid_keyboard_tick(struct hid_keyboard *k, uint64_t now) {
    if (k->repeating && now >= k->next) {
        transition(k, k->repeating, true);
        k->next = now + UINT64_C(33000000);
    }
}

uint8_t hid_leds(const struct hid_keyboard *k) {
    const uint8_t flags = k->state.locks;
    return (uint8_t)(((flags & LED_NUM) ? 1U : 0U) | ((flags & LED_CAPS) ? 2U : 0U) |
        ((flags & LED_SCROLL) ? 4U : 0U));
}
