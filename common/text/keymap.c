#include <scene/keymap.h>

struct key_symbols {
    uint32_t plain;
    uint32_t shifted;
};

static const struct key_symbols us_symbols[SCENE_KEY_COUNT] = {
    [SCENE_KEY_1] = {'1', '!'},
    [SCENE_KEY_2] = {'2', '@'},
    [SCENE_KEY_3] = {'3', '#'},
    [SCENE_KEY_4] = {'4', '$'},
    [SCENE_KEY_5] = {'5', '%'},
    [SCENE_KEY_6] = {'6', '^'},
    [SCENE_KEY_7] = {'7', '&'},
    [SCENE_KEY_8] = {'8', '*'},
    [SCENE_KEY_9] = {'9', '('},
    [SCENE_KEY_0] = {'0', ')'},
    [SCENE_KEY_MINUS] = {'-', '_'},
    [SCENE_KEY_EQUAL] = {'=', '+'},
    [SCENE_KEY_Q] = {'q', 'Q'},
    [SCENE_KEY_W] = {'w', 'W'},
    [SCENE_KEY_E] = {'e', 'E'},
    [SCENE_KEY_R] = {'r', 'R'},
    [SCENE_KEY_T] = {'t', 'T'},
    [SCENE_KEY_Y] = {'y', 'Y'},
    [SCENE_KEY_U] = {'u', 'U'},
    [SCENE_KEY_I] = {'i', 'I'},
    [SCENE_KEY_O] = {'o', 'O'},
    [SCENE_KEY_P] = {'p', 'P'},
    [SCENE_KEY_LEFT_BRACKET] = {'[', '{'},
    [SCENE_KEY_RIGHT_BRACKET] = {']', '}'},
    [SCENE_KEY_A] = {'a', 'A'},
    [SCENE_KEY_S] = {'s', 'S'},
    [SCENE_KEY_D] = {'d', 'D'},
    [SCENE_KEY_F] = {'f', 'F'},
    [SCENE_KEY_G] = {'g', 'G'},
    [SCENE_KEY_H] = {'h', 'H'},
    [SCENE_KEY_J] = {'j', 'J'},
    [SCENE_KEY_K] = {'k', 'K'},
    [SCENE_KEY_L] = {'l', 'L'},
    [SCENE_KEY_SEMICOLON] = {';', ':'},
    [SCENE_KEY_APOSTROPHE] = {'\'', '"'},
    [SCENE_KEY_GRAVE] = {'`', '~'},
    [SCENE_KEY_BACKSLASH] = {'\\', '|'},
    [SCENE_KEY_Z] = {'z', 'Z'},
    [SCENE_KEY_X] = {'x', 'X'},
    [SCENE_KEY_C] = {'c', 'C'},
    [SCENE_KEY_V] = {'v', 'V'},
    [SCENE_KEY_B] = {'b', 'B'},
    [SCENE_KEY_N] = {'n', 'N'},
    [SCENE_KEY_M] = {'m', 'M'},
    [SCENE_KEY_COMMA] = {',', '<'},
    [SCENE_KEY_PERIOD] = {'.', '>'},
    [SCENE_KEY_SLASH] = {'/', '?'},
    [SCENE_KEY_SPACE] = {' ', ' '}
};

/* Positions are named for the US physical keyboard. Unspecified pairs
 * keep their US values. ISO keyboards also supply the key next to Shift. */
static const struct key_symbols de_symbols[SCENE_KEY_COUNT] = {
    [SCENE_KEY_Y] = {'z', 'Z'}, [SCENE_KEY_Z] = {'y', 'Y'},
    [SCENE_KEY_2] = {'2', '"'}, [SCENE_KEY_3] = {'3', 0xa7},
    [SCENE_KEY_6] = {'6', '&'}, [SCENE_KEY_7] = {'7', '/'},
    [SCENE_KEY_8] = {'8', '('}, [SCENE_KEY_9] = {'9', ')'},
    [SCENE_KEY_0] = {'0', '='}, [SCENE_KEY_MINUS] = {0xdf, '?'},
    [SCENE_KEY_EQUAL] = {0xb4, 0x60}, [SCENE_KEY_GRAVE] = {'^', 0xb0},
    [SCENE_KEY_LEFT_BRACKET] = {0xfc, 0xdc},
    [SCENE_KEY_RIGHT_BRACKET] = {'+', '*'},
    [SCENE_KEY_BACKSLASH] = {'#', 0x27},
    [SCENE_KEY_SEMICOLON] = {0xf6, 0xd6}, [SCENE_KEY_APOSTROPHE] = {0xe4, 0xc4},
    [SCENE_KEY_COMMA] = {',', ';'}, [SCENE_KEY_PERIOD] = {'.', ':'},
    [SCENE_KEY_SLASH] = {'-', '_'}, [SCENE_KEY_ISO_102] = {'<', '>'}
};

static const uint32_t de_altgr[SCENE_KEY_COUNT] = {
    [SCENE_KEY_2] = 0xb2, [SCENE_KEY_3] = 0xb3, [SCENE_KEY_7] = '{',
    [SCENE_KEY_8] = '[', [SCENE_KEY_9] = ']', [SCENE_KEY_0] = '}',
    [SCENE_KEY_MINUS] = 0x5c, [SCENE_KEY_Q] = '@', [SCENE_KEY_E] = 0x20ac,
    [SCENE_KEY_RIGHT_BRACKET] = '~', [SCENE_KEY_M] = 0xb5, [SCENE_KEY_ISO_102] = '|'
};

/* Arabic 101. The four lam-alef keys expand in scene_compose_key, never
 * putting presentation forms into applications or filenames. */
static const struct key_symbols ar_symbols[SCENE_KEY_COUNT] = {
    [SCENE_KEY_GRAVE] = {0x630, 0x651}, [SCENE_KEY_9] = {'9', ')'},
    [SCENE_KEY_0] = {'0', '('},
    [SCENE_KEY_Q] = {0x636, 0x64e}, [SCENE_KEY_W] = {0x635, 0x64b},
    [SCENE_KEY_E] = {0x62b, 0x64f}, [SCENE_KEY_R] = {0x642, 0x64c},
    [SCENE_KEY_T] = {0x641, 0x644}, [SCENE_KEY_Y] = {0x63a, 0x625},
    [SCENE_KEY_U] = {0x639, 0x2018}, [SCENE_KEY_I] = {0x647, 0xf7},
    [SCENE_KEY_O] = {0x62e, 0xd7}, [SCENE_KEY_P] = {0x62d, 0x61b},
    [SCENE_KEY_LEFT_BRACKET] = {0x62c, '<'}, [SCENE_KEY_RIGHT_BRACKET] = {0x62f, '>'},
    [SCENE_KEY_A] = {0x634, 0x650}, [SCENE_KEY_S] = {0x633, 0x64d},
    [SCENE_KEY_D] = {0x64a, ']'}, [SCENE_KEY_F] = {0x628, '['},
    [SCENE_KEY_G] = {0x644, 0x644}, [SCENE_KEY_H] = {0x627, 0x623},
    [SCENE_KEY_J] = {0x62a, 0x640}, [SCENE_KEY_K] = {0x646, 0x60c},
    [SCENE_KEY_L] = {0x645, '/'}, [SCENE_KEY_SEMICOLON] = {0x643, ':'},
    [SCENE_KEY_APOSTROPHE] = {0x637, '"'}, [SCENE_KEY_Z] = {0x626, '~'},
    [SCENE_KEY_X] = {0x621, 0x652}, [SCENE_KEY_C] = {0x624, '}'},
    [SCENE_KEY_V] = {0x631, '{'}, [SCENE_KEY_B] = {0x644, 0x644},
    [SCENE_KEY_N] = {0x649, 0x622}, [SCENE_KEY_M] = {0x629, 0x2019},
    [SCENE_KEY_COMMA] = {0x648, ','}, [SCENE_KEY_PERIOD] = {0x632, '.'},
    [SCENE_KEY_SLASH] = {0x638, 0x61f}, [SCENE_KEY_ISO_102] = {'\\', '|'}
};

static const struct key_symbols intl_altgr[SCENE_KEY_COUNT] = {
    [SCENE_KEY_1] = {0xa1, 0xb9}, [SCENE_KEY_2] = {0xb2, 0},
    [SCENE_KEY_3] = {0xb3, 0}, [SCENE_KEY_4] = {0xa4, 0xa3},
    [SCENE_KEY_5] = {0x20ac, 0}, [SCENE_KEY_6] = {0xbc, 0},
    [SCENE_KEY_7] = {0xbd, 0}, [SCENE_KEY_8] = {0xbe, 0},
    [SCENE_KEY_9] = {0x2018, 0}, [SCENE_KEY_0] = {0x2019, 0},
    [SCENE_KEY_MINUS] = {0xa5, 0}, [SCENE_KEY_EQUAL] = {0xd7, 0xf7},
    [SCENE_KEY_Q] = {0xe4, 0xc4}, [SCENE_KEY_W] = {0xe5, 0xc5},
    [SCENE_KEY_E] = {0xe9, 0xc9}, [SCENE_KEY_R] = {0xae, 0},
    [SCENE_KEY_T] = {0xfe, 0xde}, [SCENE_KEY_Y] = {0xfc, 0xdc},
    [SCENE_KEY_U] = {0xfa, 0xda}, [SCENE_KEY_I] = {0xed, 0xcd},
    [SCENE_KEY_O] = {0xf3, 0xd3}, [SCENE_KEY_P] = {0xf6, 0xd6},
    [SCENE_KEY_LEFT_BRACKET] = {0xab, 0}, [SCENE_KEY_RIGHT_BRACKET] = {0xbb, 0},
    [SCENE_KEY_BACKSLASH] = {0xac, 0xa6}, [SCENE_KEY_A] = {0xe1, 0xc1},
    [SCENE_KEY_S] = {0xdf, 0xa7}, [SCENE_KEY_D] = {0xf0, 0xd0},
    [SCENE_KEY_L] = {0xf8, 0xd8}, [SCENE_KEY_SEMICOLON] = {0xb6, 0xb0},
    [SCENE_KEY_APOSTROPHE] = {0xb4, 0xa8}, [SCENE_KEY_Z] = {0xe6, 0xc6},
    [SCENE_KEY_C] = {0xa9, 0xa2}, [SCENE_KEY_N] = {0xf1, 0xd1},
    [SCENE_KEY_M] = {0xb5, 0}, [SCENE_KEY_COMMA] = {0xe7, 0xc7},
    [SCENE_KEY_SLASH] = {0xbf, 0}
};

uint32_t scene_key_action(uint32_t key, uint32_t modifiers) {
    static const uint32_t navigation[] = {
        SCENE_KEY_INSERT, SCENE_KEY_END, SCENE_KEY_DOWN, SCENE_KEY_PAGE_DOWN,
        SCENE_KEY_LEFT, SCENE_KEY_UNKNOWN, SCENE_KEY_RIGHT, SCENE_KEY_HOME,
        SCENE_KEY_UP, SCENE_KEY_PAGE_UP, SCENE_KEY_DELETE
    };
    if (key == SCENE_KEY_KP_ENTER) {
        return SCENE_KEY_ENTER;
    }
    if (key >= SCENE_KEY_KP_0 && key <= SCENE_KEY_KP_DECIMAL &&
        ((modifiers & SCENE_KEY_MODIFIER_NUM_LOCK) != 0) ==
        ((modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0)) {
        return navigation[key - SCENE_KEY_KP_0];
    }
    return key;
}

uint32_t scene_key_symbol(enum scene_keyboard_layout layout, uint32_t key, uint32_t modifiers) {
    const uint32_t allowed = SCENE_KEY_MODIFIER_SHIFT | SCENE_KEY_MODIFIER_CAPS_LOCK |
        SCENE_KEY_MODIFIER_ALT | SCENE_KEY_MODIFIER_ALTGR |
        SCENE_KEY_MODIFIER_NUM_LOCK | SCENE_KEY_MODIFIER_SCROLL_LOCK;
    if (key >= SCENE_KEY_COUNT || layout < SCENE_KEYBOARD_LAYOUT_US ||
        layout > SCENE_KEYBOARD_LAYOUT_AR || (modifiers & ~allowed) != 0) {
        return 0;
    }
    const bool altgr = (modifiers & SCENE_KEY_MODIFIER_ALTGR) != 0;
    if ((modifiers & SCENE_KEY_MODIFIER_ALT) != 0 && !altgr) {
        return 0;
    }
    key = scene_key_action(key, modifiers);
    if (key >= SCENE_KEY_KP_0 && key <= SCENE_KEY_KP_9) {
        return '0' + key - SCENE_KEY_KP_0;
    }
    switch (key) {
        case SCENE_KEY_KP_DECIMAL: return layout == SCENE_KEYBOARD_LAYOUT_DE ? ',' : '.';
        case SCENE_KEY_KP_ADD: return '+';
        case SCENE_KEY_KP_SUBTRACT: return '-';
        case SCENE_KEY_KP_MULTIPLY: return '*';
        case SCENE_KEY_KP_DIVIDE: return '/';
        default: break;
    }
    bool shifted = (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0;
    struct key_symbols pair = us_symbols[key];
    if (altgr) {
        if (layout == SCENE_KEYBOARD_LAYOUT_DE) {
            if (shifted && key == SCENE_KEY_MINUS) {
                return 0x1e9e;
            }
            return shifted ? 0 : de_altgr[key];
        }
        if (layout != SCENE_KEYBOARD_LAYOUT_INTL) {
            return 0;
        }
        pair = intl_altgr[key];
    } else if (layout == SCENE_KEYBOARD_LAYOUT_AR && ar_symbols[key].plain) {
        pair = ar_symbols[key];
    } else if (layout == SCENE_KEYBOARD_LAYOUT_DE && de_symbols[key].plain != 0) {
        pair = de_symbols[key];
    }
    if ((modifiers & SCENE_KEY_MODIFIER_CAPS_LOCK) != 0 &&
        ((pair.plain >= 'a' && pair.plain <= 'z') ||
        (pair.plain >= 0xe0 && pair.plain <= 0xfe && pair.shifted + 32U == pair.plain))) {
        shifted = !shifted;
    }
    return shifted ? pair.shifted : pair.plain;
}

struct letter {
    uint32_t accent;
    uint32_t base;
    uint32_t upper;
    uint32_t lower;
};

static const struct letter latin[] = {
    {0x27, 'A', 0xc1, 0xe1}, {0x27, 'E', 0xc9, 0xe9}, {0x27, 'I', 0xcd, 0xed},
    {0x27, 'O', 0xd3, 0xf3}, {0x27, 'U', 0xda, 0xfa}, {0x27, 'Y', 0xdd, 0xfd},
    {0x27, 'C', 0xc7, 0xe7},
    {0x60, 'A', 0xc0, 0xe0}, {0x60, 'E', 0xc8, 0xe8}, {0x60, 'I', 0xcc, 0xec},
    {0x60, 'O', 0xd2, 0xf2}, {0x60, 'U', 0xd9, 0xf9},
    {'^', 'A', 0xc2, 0xe2}, {'^', 'E', 0xca, 0xea}, {'^', 'I', 0xce, 0xee},
    {'^', 'O', 0xd4, 0xf4}, {'^', 'U', 0xdb, 0xfb},
    {'"', 'A', 0xc4, 0xe4}, {'"', 'E', 0xcb, 0xeb}, {'"', 'I', 0xcf, 0xef},
    {'"', 'O', 0xd6, 0xf6}, {'"', 'U', 0xdc, 0xfc}, {'"', 'Y', 0x178, 0xff},
    {'~', 'A', 0xc3, 0xe3}, {'~', 'N', 0xd1, 0xf1}, {'~', 'O', 0xd5, 0xf5},
    {0xb0, 'A', 0xc5, 0xe5}
};

bool scene_latin_parts(uint32_t scalar, uint32_t *base, uint32_t *accent) {
    for (size_t i = 0; i < sizeof(latin) / sizeof(latin[0]); ++i) {
        if (scalar == latin[i].upper || scalar == latin[i].lower) {
            *base = latin[i].base + (scalar == latin[i].lower ? 32U : 0U);
            *accent = latin[i].base == 'C' ? 0xb8 : latin[i].accent;
            return true;
        }
    }
    return false;
}

static bool is_accent(enum scene_keyboard_layout layout, uint32_t scalar) {
    if (layout == SCENE_KEYBOARD_LAYOUT_INTL) {
        return scalar == 0x27 || scalar == '"' || scalar == 0x60 || scalar == '^' || scalar == '~';
    }
    return layout == SCENE_KEYBOARD_LAYOUT_DE &&
        (scalar == 0xb4 || scalar == 0x60 || scalar == '^');
}

size_t scene_compose_key(struct scene_composition *state, uint32_t key,
        uint32_t modifiers, bool repeat, uint32_t output[2]) {
    if (state == 0 || output == 0) {
        return 0;
    }
    if (key == SCENE_KEY_ESCAPE || key == SCENE_KEY_BACKSPACE) {
        state->accent = 0;
        return 0;
    }
    const uint32_t symbol = scene_key_symbol(state->layout, key, modifiers);
    if (symbol == 0) {
        return 0;
    }
    const uint32_t previous = state->accent;
    if (state->layout == SCENE_KEYBOARD_LAYOUT_AR && symbol == 0x644) {
        state->accent = 0;
        const bool shift = (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0;
        output[0] = symbol;
        if (key == SCENE_KEY_B || (shift && (key == SCENE_KEY_T || key == SCENE_KEY_G))) {
            output[1] = key == SCENE_KEY_T ? 0x625 : key == SCENE_KEY_G ? 0x623 :
                shift ? 0x622 : 0x627;
            return 2;
        }
        return 1;
    }
    const bool dead = !(modifiers & SCENE_KEY_MODIFIER_ALTGR) &&
        is_accent(state->layout, symbol);
    if (dead && repeat) {
        return 0;
    }
    state->accent = 0;
    if (previous != 0) {
        if (symbol == ' ' || symbol == previous) {
            output[0] = previous;
            return 1;
        }
        const uint32_t accent = previous == 0xb4 ? 0x27 : previous;
        for (size_t i = 0; i < sizeof(latin) / sizeof(latin[0]); ++i) {
            if (accent == latin[i].accent &&
                (symbol == latin[i].base || symbol == latin[i].base + 32U)) {
                output[0] = symbol == latin[i].base ? latin[i].upper : latin[i].lower;
                return 1;
            }
        }
        output[0] = previous;
    }
    if (dead) {
        state->accent = symbol;
        return previous != 0 ? 1U : 0U;
    }
    output[previous != 0 ? 1 : 0] = symbol;
    return previous != 0 ? 2U : 1U;
}
