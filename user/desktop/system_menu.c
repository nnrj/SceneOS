#include "windows.h"
#include <scene/keys.h>

/* Standard window commands belong to the desktop. Keep the PID as well
 * as the slot so that an exit and relaunch cannot inherit a pending click. */
enum { RESTORE, MOVE, SIZE, MINIMIZE, MAXIMIZE, CLOSE, ITEMS };
enum { WIDTH = 220, ENTRY = 34, PAD = 6 };
enum { COPY, PASTE, SELECT_ALL, EDIT_ITEMS };
static const char *const edits[EDIT_ITEMS] = {"Copy", "Paste", "Select all"};
static const uint32_t edit_keys[EDIT_ITEMS] = {SCENE_KEY_C, SCENE_KEY_V, SCENE_KEY_A};
static int text_menu, count, height;
static const char *const names[ITEMS] = {
    "Restore", "Move", "Size", "Minimize", "Maximize", "Close"
};
static const uint32_t shortcuts[ITEMS] = {
    SCENE_KEY_R, SCENE_KEY_M, SCENE_KEY_S, SCENE_KEY_N, SCENE_KEY_X, SCENE_KEY_C
};
static uint64_t owner;
static int slot, left, top, selected, pressed, adjusting;
static int horizontal, vertical;
static struct bounds target;

void system_cancel(void) {
    if (owner) {
        owner = 0;
        redraw = 1;
    }
}

int system_active(void) {
    if (owner && (focus != slot || windows[slot].pid != owner ||
            windows[slot].closing || windows[slot].minimized || menu ||
            switcher_active() || review_active())) {
        system_cancel();
    }
    return owner != 0;
}

static int enabled(int item) {
    if (text_menu) {
        return item >= 0 && item < EDIT_ITEMS;
    }
    const struct window *w = &windows[slot];
    switch (item) {
        case RESTORE: return w->maximized || w->snapped;
        case MOVE: return !w->maximized;
        case SIZE: case MAXIMIZE: return w->min_width && !w->maximized;
        case MINIMIZE: case CLOSE: return 1;
        default: return 0;
    }
}

static void open_menu(int id, int x, int y, int text) {
    const struct window *w = &windows[id];
    if (w->closing || !w->ready || w->minimized) {
        return;
    }
    cancel_composition();
    drag_cancel();
    cancel_drag();
    activate(id);
    owner = w->pid;
    slot = id;
    text_menu = text;
    count = text_menu ? EDIT_ITEMS : ITEMS;
    height = count * ENTRY + 2 * PAD;
    selected = text_menu ? COPY : w->maximized ? RESTORE : MOVE;
    adjusting = 0;
    pressed = -1;
    left = clamp(x, 2, screen.width - WIDTH - 2);
    top = clamp(y, 2, screen.height - BAR - height - 2);
    redraw = 1;
}

void system_open(int id, int x, int y) {
    open_menu(id, x, y, 0);
}

void text_menu_open(int id, int x, int y) {
    open_menu(id, x, y, 1);
}

static void invoke(int item) {
    if (!enabled(item)) {
        return;
    }
    if (text_menu) {
        system_cancel();
        if (item == SELECT_ALL) {
            enqueue(slot, WINDOW_KEY, 1, SCENE_KEY_MODIFIER_CONTROL, 0);
        } else {
            const uint32_t mods = SCENE_KEY_MODIFIER_CONTROL |
                (item == COPY ? SCENE_KEY_MODIFIER_SHIFT : 0);
            clipboard_key(edit_keys[item], mods, 0);
        }
        return;
    }
    if (item == SIZE || item == MOVE) {
        const struct window *w = &windows[slot];
        adjusting = item;
        horizontal = vertical = 0;
        target = (struct bounds){w->x, w->y, w->client.width, w->client.height};
        redraw = 1;
        return;
    }
    system_cancel();
    if (item == CLOSE) {
        request_close(slot);
    } else if (item == MINIMIZE) {
        minimize(slot);
    } else if (item == RESTORE) {
        window_arrow(slot, SCENE_KEY_DOWN);
    } else {
        toggle_maximize(slot);
    }
}

static void finish(void) {
    if (adjusting == MOVE) {
        windows[slot].snapped = 0;
        windows[slot].x = target.x;
        windows[slot].y = target.y;
    } else {
        if (resize_window(slot, target)) {
            windows[slot].snapped = 0;
        }
    }
    system_cancel();
}

/* First arrow on each axis picks an edge. Opposite arrows can then
 * reverse direction without moving the other side of the window. */
static void adjust(int dx, int dy) {
    const struct window *w = &windows[slot];
    const int right = screen.width - 2;
    const int bottom = screen.height - BAR - TITLE - 4;
    if (adjusting == MOVE) {
        target.x = clamp(target.x + dx, 2, right - target.width);
        target.y = clamp(target.y + dy, 2, bottom - target.height);
    } else {
        if (!horizontal) {
            horizontal = dx;
        }
        if (!vertical) {
            vertical = dy;
        }
        if (horizontal < 0) {
            const int end = target.x + target.width;
            target.x = clamp(target.x + dx, 2, end - w->min_width);
            target.width = end - target.x;
        } else {
            target.width = clamp(target.width + dx, w->min_width, right - target.x);
        }
        if (vertical < 0) {
            const int end = target.y + target.height;
            target.y = clamp(target.y + dy, 2, end - w->min_height);
            target.height = end - target.y;
        } else {
            target.height = clamp(target.height + dy, w->min_height, bottom - target.y);
        }
    }
    redraw = 1;
}

int system_key(uint32_t code, uint32_t modifiers, int repeat) {
    const int alt = (modifiers & (SCENE_KEY_MODIFIER_ALT | SCENE_KEY_MODIFIER_ALTGR |
        SCENE_KEY_MODIFIER_CONTROL)) == SCENE_KEY_MODIFIER_ALT;
    if (!system_active()) {
        if (focus >= 0 && windows[focus].selectable && !menu &&
                (code == SCENE_KEY_MENU || (code == SCENE_KEY_F10 &&
                (modifiers & SCENE_KEY_MODIFIER_SHIFT)))) {
            if (!repeat) {
                text_menu_open(focus, windows[focus].x + 12, windows[focus].y + TITLE);
            }
            return 1;
        }
        if (focus < 0 || menu || code != SCENE_KEY_SPACE || !alt) {
            return 0;
        }
        if (!repeat) {
            system_open(focus, windows[focus].x, windows[focus].y + TITLE);
        }
        return 1;
    }
    if ((code == SCENE_KEY_ESCAPE && !(modifiers & SCENE_KEY_MODIFIER_CONTROL)) ||
            (alt && code == SCENE_KEY_SPACE)) {
        if (!repeat) {
            system_cancel();
        }
    } else if ((alt && code == SCENE_KEY_F4) || code == SCENE_KEY_F1 ||
            (code == SCENE_KEY_ESCAPE && (modifiers & SCENE_KEY_MODIFIER_CONTROL))) {
        system_cancel();
        return 0;
    } else if (code == SCENE_KEY_ENTER || code == SCENE_KEY_KP_ENTER) {
        if (!repeat) {
            if (adjusting) {
                finish();
            } else {
                invoke(selected);
            }
        }
    } else if (adjusting) {
        const int step = modifiers & SCENE_KEY_MODIFIER_CONTROL ? 1 : 8;
        adjust((code == SCENE_KEY_RIGHT) * step - (code == SCENE_KEY_LEFT) * step,
            (code == SCENE_KEY_DOWN) * step - (code == SCENE_KEY_UP) * step);
    } else if (code == SCENE_KEY_UP || code == SCENE_KEY_DOWN || code == SCENE_KEY_TAB) {
        const int reverse = code == SCENE_KEY_UP ||
            (code == SCENE_KEY_TAB && (modifiers & SCENE_KEY_MODIFIER_SHIFT));
        do {
            selected = (selected + (reverse ? count - 1 : 1)) % count;
        } while (!enabled(selected));
        redraw = 1;
    } else if (!repeat) {
        for (int i = 0; i < count; ++i) {
            if (code == (text_menu ? edit_keys[i] : shortcuts[i])) {
                invoke(i);
                break;
            }
        }
    }
    return 1;
}

void system_pointer(const struct scene_event *e) {
    const uint32_t down = e->changed & e->buttons;
    if (adjusting) {
        if (down & SCENE_BUTTON_LEFT) {
            finish();
        } else if (down) {
            system_cancel();
        }
        return;
    }
    const int inside = mx >= left + PAD && mx < left + WIDTH - PAD &&
        my >= top + PAD && my < top + height - PAD;
    const int item = inside ? (my - top - PAD) / ENTRY : -1;
    if (selected != item) {
        selected = item;
        redraw = 1;
    }
    if (down && !inside) {
        system_cancel();
    } else if (down & SCENE_BUTTON_LEFT) {
        pressed = item;
        redraw = 1;
    } else if (e->changed & SCENE_BUTTON_LEFT) {
        if (pressed == item) {
            invoke(item);
        }
        pressed = -1;
        redraw = 1;
    }
}

void system_panel(void) {
    if (!system_active()) {
        return;
    }
    if (adjusting) {
        paint_outline(target);
        const int x = (screen.width - 452) / 2;
        const int y = screen.height - BAR - 48;
        round_box(screen, x, y, 452, 38, 6, 0xff102b40);
        label(screen, x + 14, y + 11,
            adjusting == SIZE ? "Size  arrows   Enter OK  Esc cancel" :
                                "Move  arrows   Enter OK  Esc cancel", 2, 0xffeffafa);
        return;
    }
    round_box(screen, left - 3, top, WIDTH + 6, height + 6, 10, 0x44051930);
    round_box(screen, left, top, WIDTH, height, 8, style(0xfff3f8f9, 0xff192e47));
    static const char *const text_hints[EDIT_ITEMS] = {"Ctrl+Ins", "Ctrl+V", "Ctrl+A"};
    static const char *const hints[ITEMS] = {"R", "M", "S", "N", "X", "Alt+F4"};
    for (int i = 0; i < count; ++i) {
        const int y = top + PAD + i * ENTRY;
        const int active = enabled(i);
        if (selected == i && active) {
            round_box(screen, left + PAD, y, WIDTH - 2 * PAD, ENTRY, 4,
                pressed == i ? style(0xffacd4de, 0xff31627a) : style(0xffd1e8ef, 0xff294c67));
        }
        const uint32_t ink = active ? style(0xff102b40, 0xfff2f9fa) : style(0xff829399, 0xff718295);
        const char *hint = text_menu ? text_hints[i] : hints[i];
        label(screen, left + 16, y + 9, text_menu ? edits[i] : names[i], 2, ink);
        label(screen, left + WIDTH - 16 - (int)strlen(hint) * 12, y + 9, hint, 2, ink);
    }
}
