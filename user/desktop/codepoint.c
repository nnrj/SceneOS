#include "windows.h"
#include <cells.h>
#include <scene/keymap.h>
#include <scene/utf8.h>

#define PANEL_W 456
#define PANEL_H 76
#define DIGITS 6U

static struct {
    int active, invalid;
    unsigned length;
    uint32_t value;
    char hex[DIGITS + 1U];
} input;

int codepoint_active(void) {
    return input.active;
}

void codepoint_cancel(void) {
    if (input.active) {
        memset(&input, 0, sizeof(input));
        redraw = 1;
    }
}

/* Match the Terminal and Files text boundary. Never turn a control
 * character into a key or commit a silently truncated value. */
static size_t encode(char text[5]) {
    const uint32_t c = input.value;
    if (input.invalid || c < 32U || (c >= 127U && c < 160U) || c == SCENE_UTF8_INVALID) {
        return 0;
    }
    const size_t n = scene_text_input_encode_utf8(c, (uint8_t *)text, 4);
    text[n] = 0;
    return n;
}

static void commit(void) {
    char text[5];
    const size_t n = encode(text);
    if (!n) {
        return;
    }
    struct window_packet *p = enqueue(focus, WINDOW_INSERT, 0, 0, 0);
    if (p) {
        memcpy(p->text, text, n + 1U);
    }
    codepoint_cancel();
}

static void digit(uint32_t c) {
    if (input.length == DIGITS || !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
        input.invalid = 1;
    } else if (!input.invalid) {
        input.value = input.value * 16U + (c <= '9' ? c - '0' : c - 'a' + 10U);
        input.hex[input.length++] = (char)(c <= '9' ? c : c - 'a' + 'A');
    }
}

int codepoint_key(uint32_t code, uint32_t modifiers, int repeat) {
    const uint32_t chord = SCENE_KEY_MODIFIER_CONTROL | SCENE_KEY_MODIFIER_SHIFT;
    if (code == SCENE_KEY_U && (modifiers & (chord | SCENE_KEY_MODIFIER_ALT |
            SCENE_KEY_MODIFIER_ALTGR)) == chord) {
        if (!repeat) {
            cancel_composition();
            input.active = 1;
            redraw = 1;
        }
        return 1;
    }
    if (!input.active) {
        return 0;
    }
    if (code == SCENE_KEY_ESCAPE) {
        codepoint_cancel();
    } else if (code == SCENE_KEY_ENTER || code == SCENE_KEY_KP_ENTER || code == SCENE_KEY_SPACE) {
        if (!repeat) {
            commit();
        }
    } else if (code == SCENE_KEY_BACKSPACE) {
        if (input.invalid) {
            input.invalid = 0;
        } else if (input.length) {
            input.value >>= 4;
            input.hex[--input.length] = 0;
        } else {
            codepoint_cancel();
        }
        redraw = 1;
    } else {
        /* Use physical digit positions even with Shift still held. */
        const uint32_t c = scene_key_symbol(SCENE_KEYBOARD_LAYOUT_US, code,
            SCENE_KEY_MODIFIER_NUM_LOCK);
        if (c && !repeat) {
            digit(c);
            redraw = 1;
        }
    }
    return 1;
}

static int top(void) {
    return screen.height - BAR - PANEL_H - 8;
}

int codepoint_click(int x, int y) {
    if (!input.active) {
        return 0;
    }
    x -= (screen.width - PANEL_W) / 2;
    y -= top();
    if (x >= 0 && x < PANEL_W && y >= 0 && y < PANEL_H) {
        if (x >= 372 && x < 440 && y >= 10 && y < 66) {
            commit();
        }
        return 1;
    }
    codepoint_cancel();
    return 0;
}

void codepoint_panel(void) {
    if (!input.active) {
        return;
    }
    const int x = (screen.width - PANEL_W) / 2;
    const int y = top();
    char preview[5];
    const int valid = encode(preview) != 0;
    round_box(screen, x, y, PANEL_W, PANEL_H, 10, 0xff112f43);
    label(screen, x + 18, y + 13, "Unicode", 2, 0xfff2f9fa);
    label(screen, x + 136, y + 13, "U+", 2, 0xffabc9d5);
    label(screen, x + 160, y + 13, input.hex, 2, valid ? 0xff7fe5c4 : 0xffffb699);
    box(screen, x + 160 + 12 * (int)input.length, y + 29, 10, 2, 0xff7fe5c4);
    const char *hint = input.invalid ? "Backspace to correct" :
        !valid && input.length ? "Invalid code point" : "Enter  Insert    Esc  Cancel";
    label(screen, x + 18, y + 46, hint, 2, 0xffabc9d5);
    round_box(screen, x + 372, y + 10, 68, 56, 6, valid ? 0xff276255 : 0xff183448);
    if (valid) {
        label(screen, x + 406 - 12 * (int)cell_width(input.value), y + 22, preview, 4, 0xfff2f9fa);
    }
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
int codepoint_test(void) {
    if (extra_glyph(0x10000) != 0 || cell_width(0x10400) != 1 ||
        cell_width(0x1f680) != 2 || cell_width(0x20000) != 2 ||
        cell_width(0x3237f) != 2 || extra_glyph(0x32380) != -1 ||
        extra_glyph(0xffff) != -1 || cell_width(UINT32_MAX) != 1) {
        return 0;
    }
    const uint32_t invalid[] = {0, 10, 31, 127, 159, 0xd800, 0xdfff, 0xfffd, 0x110000};
    char buf[5];
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
        input.value = invalid[i];
        if (encode(buf)) {
            return 0;
        }
    }
    input.value = 0;
    if (codepoint_key(SCENE_KEY_U, SCENE_KEY_MODIFIER_CONTROL, 0)) {
        return 0;
    }
    codepoint_key(SCENE_KEY_U, SCENE_KEY_MODIFIER_CONTROL | SCENE_KEY_MODIFIER_SHIFT, 0);
    const uint32_t codes[] = {SCENE_KEY_0, SCENE_KEY_1, SCENE_KEY_F, SCENE_KEY_6,
        SCENE_KEY_KP_8, SCENE_KEY_0, SCENE_KEY_1};
    for (size_t i = 0; i < sizeof(codes) / sizeof(*codes); ++i) {
        codepoint_key(codes[i], SCENE_KEY_MODIFIER_SHIFT, 0);
    }
    if (encode(buf) || !input.invalid) {
        return 0;
    }
    codepoint_key(SCENE_KEY_BACKSPACE, 0, 0);
    if (encode(buf) != 4 || strcmp(buf, "\xf0\x9f\x9a\x80")) {
        return 0;
    }
    codepoint_key(SCENE_KEY_ESCAPE, 0, 0);
    return !codepoint_active() && !input.value && !input.length;
}
#endif
