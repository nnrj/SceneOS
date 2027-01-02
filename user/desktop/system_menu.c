#include "windows.h"
#include <scene/keys.h>

/* Standard window commands belong to the desktop. Keep the PID as well
 * as the slot so that an exit and relaunch cannot inherit a pending click. */
enum { RESTORE, MOVE, SIZE, MINIMIZE, MAXIMIZE, CLOSE, ITEMS, SWITCH_TASK, NEW_INSTANCE };
enum { WIDTH = 220, ENTRY = 34, PAD = 6 };
enum { COPY, PASTE, SELECT_ALL, EDIT_ITEMS };
static const char *const edits[EDIT_ITEMS] = {"Copy", "Paste", "Select all"};
static const uint32_t edit_keys[EDIT_ITEMS] = {SCENE_KEY_C, SCENE_KEY_V, SCENE_KEY_A};
enum menu_kind { CAPTION, TEXT, ROW, FOLDER, BACKGROUND, SHORTCUT, TASK, BAR_MENU };
struct menu_command {
    const char *name, *hint;
    uint32_t shortcut, action;
};
static const struct menu_command row_commands[] = {
    {"Open", "Enter", SCENE_KEY_O, WINDOW_CONTEXT_OPEN},
    {"Copy", "Ctrl+C", SCENE_KEY_C, WINDOW_COPY},
    {"Rename", "F2", SCENE_KEY_R, WINDOW_CONTEXT_RENAME},
    {"Delete", "Del", SCENE_KEY_D, WINDOW_CONTEXT_REMOVE},
    {"Properties", "Alt+Enter", SCENE_KEY_P, WINDOW_CONTEXT_DETAILS}
};
static const struct menu_command folder_commands[] = {
    {"New folder", "Ctrl+Shift+N", SCENE_KEY_N, WINDOW_CONTEXT_NEW},
    {"Paste", "Ctrl+V", SCENE_KEY_V, WINDOW_PASTE},
    {"Refresh", "F5", SCENE_KEY_R, WINDOW_CONTEXT_REFRESH}
};
enum { RUN_APP, ARRANGE, VISIBILITY, SAVE_LAYOUT, BROWSE, CONFIGURE };
static const struct menu_command desktop_commands[] = {
    {"Open", "Enter", SCENE_KEY_O, RUN_APP},
    {"Arrange icons", "A", SCENE_KEY_A, ARRANGE},
    {"Hide icons", "V", SCENE_KEY_V, VISIBILITY},
    {"Save layout", "S", SCENE_KEY_S, SAVE_LAYOUT},
    {"Files", "Win+E", SCENE_KEY_F, BROWSE},
    {"Settings", "Win+I", SCENE_KEY_I, CONFIGURE}
};
static const struct menu_command task_commands[] = {
    {"Switch to", "Enter", SCENE_KEY_S, SWITCH_TASK},
    {"New window", "W", SCENE_KEY_W, NEW_INSTANCE},
    {"Minimize", "N", SCENE_KEY_N, MINIMIZE},
    {"Maximize", "X", SCENE_KEY_X, MAXIMIZE},
    {"Close window", "C", SCENE_KEY_C, CLOSE}
};
enum { BAR_SHOW, BAR_SEARCH, BAR_FILES, BAR_SETTINGS, BAR_TERMINAL };
static const struct menu_command bar_commands[] = {
    {"Show desktop", "Win+D", SCENE_KEY_D, BAR_SHOW},
    {"Search apps", "Win+S", SCENE_KEY_S, BAR_SEARCH},
    {"Files", "Win+E", SCENE_KEY_E, BAR_FILES},
    {"Settings", "Win+I", SCENE_KEY_I, BAR_SETTINGS},
    {"Terminal", "T", SCENE_KEY_T, BAR_TERMINAL}
};
static int shortcut_app;
static enum menu_kind kind;
static const struct menu_command *commands;
static int count, height, width, item_y;
static const char *const names[ITEMS] = {
    "Restore", "Move", "Size", "Minimize", "Maximize", "Close"
};
static const uint32_t shortcuts[ITEMS] = {
    SCENE_KEY_R, SCENE_KEY_M, SCENE_KEY_S, SCENE_KEY_N, SCENE_KEY_X, SCENE_KEY_C
};
static uint64_t owner;
static int slot, left, top, selected, pressed, adjusting;
static int horizontal, vertical, menu_x, menu_y;
static struct bounds target;

void system_cancel(void) {
    if (owner) {
        owner = 0;
        redraw = 1;
    }
}

int system_active(void) {
    if (!owner) {
        return 0;
    }
    /* Task menus can target background and minimized clients. They never
     * bring one forward until the user requests it. */
    const int task = kind == TASK || kind == BAR_MENU;
    if ((!task && focus != slot) || (slot >= 0 && (windows[slot].pid != owner ||
            windows[slot].closing || (!task && (windows[slot].minimized || windows[slot].overflow)))) ||
            menu || switcher_active() || review_active()) {
        system_cancel();
    }
    return owner != 0;
}

static int enabled(int item) {
    if (item < 0 || item >= count) {
        return 0;
    }
    if (kind == TASK) {
        const struct window *win = slot < 0 ? 0 : &windows[slot];
        switch (commands[item].action) {
            case SWITCH_TASK: return 1;
            case NEW_INSTANCE: return shortcut_app != APP_SETTINGS && window_count < WINDOWS;
            case MINIMIZE: return win && !win->minimized;
            case MAXIMIZE: return win && win->min_width;
            case CLOSE: return win != 0;
            default: return 0;
        }
    }
    if (slot < 0 || kind == TEXT) {
        return 1;
    }
    const struct window *w = &windows[slot];
    if (commands) {
        const int writable = (w->context.flags & WINDOW_CONTEXT_WRITABLE) != 0;
        switch (commands[item].action) {
            case WINDOW_PASTE: return writable && clipboard_has_path();
            case WINDOW_CONTEXT_NEW:
            case WINDOW_CONTEXT_RENAME:
            case WINDOW_CONTEXT_REMOVE: return writable;
            default: return 1;
        }
    }
    switch (item) {
        case RESTORE: return w->maximized || w->snapped;
        case MOVE: return !w->maximized;
        case SIZE: case MAXIMIZE: return w->min_width && !w->maximized;
        case MINIMIZE: case CLOSE: return 1;
        default: return 0;
    }
}

static void open_menu(int id, int x, int y, enum menu_kind type) {
    const struct window *w = id >= 0 ? &windows[id] : 0;
    if (w && (w->closing || !w->ready || (w->minimized && type != TASK))) {
        return;
    }
    cancel_composition();
    control_cancel();
    drag_cancel();
    cancel_drag();
    if (w && type != TASK) {
        activate(id);
    }
    owner = w ? w->pid : UINT64_MAX;
    slot = id;
    kind = type;
    commands = 0;
    switch (kind) {
        case ROW:
            commands = row_commands;
            count = (int)(sizeof(row_commands) / sizeof(*commands));
            break;
        case FOLDER:
            commands = folder_commands;
            count = (int)(sizeof(folder_commands) / sizeof(*commands));
            break;
        case TASK:
            commands = task_commands;
            count = id >= 0 ? (int)(sizeof(task_commands) / sizeof(*commands)) : 1;
            break;
        case BAR_MENU:
            commands = bar_commands;
            count = (int)(sizeof(bar_commands) / sizeof(*commands));
            break;
        case SHORTCUT: case BACKGROUND:
            commands = desktop_commands + (kind == BACKGROUND);
            count = (int)(sizeof(desktop_commands) / sizeof(*commands)) - (kind == BACKGROUND);
            break;
        default:
            count = kind == TEXT ? EDIT_ITEMS : ITEMS;
            break;
    }
    width = commands ? 312 : kind == TEXT ? 244 : WIDTH;
    height = count * ENTRY + 2 * PAD;
    selected = kind == CAPTION ? (w->maximized ? RESTORE : MOVE) : 0;
    while (selected < count && !enabled(selected)) {
        ++selected;
    }
    adjusting = 0;
    pressed = -1;
    menu_x = mx;
    menu_y = my;
    left = clamp(x, 2, screen.width - width - 2);
    top = clamp(y, 2, screen.height - BAR - height - 2);
    redraw = 1;
}

void task_menu_open(int id, int app, int x, int y) {
    shortcut_app = app;
    open_menu(id, x, y, app < 0 ? BAR_MENU : TASK);
}

void shortcuts_menu_open(int app, int x, int y) {
    shortcut_app = app;
    open_menu(-1, x, y, app < 0 ? BACKGROUND : SHORTCUT);
}

void system_open(int id, int x, int y) {
    open_menu(id, x, y, CAPTION);
}

void text_menu_open(int id, int x, int y) {
    open_menu(id, x, y, TEXT);
}

/* The target and any command share a client queue. In particular, Copy
 * cannot race ahead of a right press on an initially unselected row. */
void item_menu_open(int id, int x, int y) {
    const struct window *w = &windows[id];
    const struct window_context *c = &w->context;
    const int keyboard = x < 0;
    const int list = (c->flags & WINDOW_CONTEXT_LIST) != 0;
    const int offscreen = keyboard && w->items.height && c->selected_y == UINT32_MAX;
    const int field = keyboard ? (c->flags & WINDOW_CONTEXT_EDITING) != 0 :
        (unsigned)x - c->field_x < c->field_width && (unsigned)y - c->field_y < c->field_height;
    if (keyboard) {
        x = field ? (int)c->field_x : w->items.x + 8;
        y = field ? (int)(c->field_y + c->field_height) :
            w->items.height && !offscreen ? (int)c->selected_y : w->items.y;
    }
    const int inside = list && x >= w->items.x && x - w->items.x < w->items.width &&
        y >= w->items.y && (unsigned)(y - w->items.y) < c->list_height;
    if ((!inside && !field) || !w->clipboard || !w->paste_file || w->overflow) {
        return;
    }
    const int row = inside && y - w->items.y < w->items.height;
    const uint32_t target_kind = field ? WINDOW_CONTEXT_FIELD :
        row ? WINDOW_CONTEXT_ROW : WINDOW_CONTEXT_FOLDER;
    item_y = row && offscreen ? -1 : y;
    if (!enqueue(id, WINDOW_CONTEXT, target_kind, x, item_y)) {
        return;
    }
    open_menu(id, keyboard ? w->x + x : mx, keyboard ? w->y + TITLE + y : my,
        field ? TEXT : row ? ROW : FOLDER);
}

static void invoke(int item) {
    if (!enabled(item)) {
        return;
    }
    if (commands) {
        const uint32_t action = commands[item].action;
        system_cancel();
        if (kind == TASK) {
            if (slot < 0 || action == NEW_INSTANCE) {
                open_app(shortcut_app);
            } else if (action == CLOSE) {
                request_close(slot);
            } else if (action == MINIMIZE) {
                minimize(slot);
            } else {
                activate(slot);
                if (action == MAXIMIZE) {
                    toggle_maximize(slot);
                }
            }
        } else if (kind == BAR_MENU) {
            switch (action) {
                case BAR_SHOW: show_desktop(); break;
                case BAR_SEARCH: launcher_toggle(); break;
                case BAR_FILES: open_app(APP_FILES); break;
                case BAR_SETTINGS: open_app(APP_SETTINGS); break;
                case BAR_TERMINAL: open_app(APP_TERMINAL); break;
            }
        } else if (slot < 0) {
            switch (action) {
                case RUN_APP: open_app(shortcut_app); break;
                case ARRANGE: shortcuts_arrange(); break;
                case VISIBILITY: shortcuts_toggle(); break;
                case SAVE_LAYOUT: shortcuts_save(); break;
                case BROWSE: open_app(APP_FILES); break;
                case CONFIGURE: open_app(APP_SETTINGS); break;
            }
        } else if (action == WINDOW_COPY || action == WINDOW_PASTE) {
            clipboard_key(commands[item].shortcut, SCENE_KEY_MODIFIER_CONTROL, 0);
        } else {
            enqueue(slot, WINDOW_CONTEXT, action, 0, item_y);
        }
        return;
    }
    if (kind == TEXT) {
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
        if (focus >= 0 && (windows[focus].selectable || windows[focus].item_view) && !menu &&
                (code == SCENE_KEY_MENU || (code == SCENE_KEY_F10 &&
                (modifiers & SCENE_KEY_MODIFIER_SHIFT)))) {
            if (!repeat) {
                if (windows[focus].item_view) {
                    item_menu_open(focus, -1, -1);
                } else {
                    text_menu_open(focus, windows[focus].x + 12, windows[focus].y + TITLE);
                }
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
    } else if (commands && !repeat && ((kind == ROW && (code == SCENE_KEY_F2 ||
            code == SCENE_KEY_DELETE || (alt && (code == SCENE_KEY_ENTER || code == SCENE_KEY_KP_ENTER)))) ||
            (kind == FOLDER && code == SCENE_KEY_F5))) {
        const uint32_t action = code == SCENE_KEY_F2 ? WINDOW_CONTEXT_RENAME :
            code == SCENE_KEY_DELETE ? WINDOW_CONTEXT_REMOVE :
            code == SCENE_KEY_F5 ? WINDOW_CONTEXT_REFRESH : WINDOW_CONTEXT_DETAILS;
        for (int i = 0; i < count; ++i) {
            if (commands[i].action == action) {
                invoke(i);
                break;
            }
        }
    } else if (code == SCENE_KEY_ENTER || code == SCENE_KEY_KP_ENTER || code == SCENE_KEY_SPACE) {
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
        if (selected < 0) {
            selected = reverse ? 0 : count - 1;
        }
        do {
            selected = (selected + (reverse ? count - 1 : 1)) % count;
        } while (!enabled(selected));
        redraw = 1;
    } else if (!repeat) {
        for (int i = 0; i < count; ++i) {
            const uint32_t shortcut = commands ? commands[i].shortcut :
                kind == TEXT ? edit_keys[i] : shortcuts[i];
            if (code == shortcut) {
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
    /* Tablet reports contain absolute coordinates even on release. Keep
     * keyboard focus until a real pointer move or a left-button action. */
    if (mx == menu_x && my == menu_y && !(e->changed & SCENE_BUTTON_LEFT) && !down) {
        return;
    }
    menu_x = mx;
    menu_y = my;
    const int inside = mx >= left + PAD && mx < left + width - PAD &&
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
    round_box(screen, left - 3, top, width + 6, height + 6, 10, 0x44051930);
    round_box(screen, left, top, width, height, 8, style(0xfff3f8f9, 0xff192e47));
    static const char *const text_hints[EDIT_ITEMS] = {"Ctrl+Ins", "Ctrl+V", "Ctrl+A"};
    static const char *const hints[ITEMS] = {"R", "M", "S", "N", "X", "Alt+F4"};
    for (int i = 0; i < count; ++i) {
        const int y = top + PAD + i * ENTRY;
        const int active = enabled(i);
        if (selected == i && active) {
            round_box(screen, left + PAD, y, width - 2 * PAD, ENTRY, 4,
                pressed == i ? style(0xffacd4de, 0xff31627a) : style(0xffd1e8ef, 0xff294c67));
        }
        const uint32_t ink = active ? style(0xff102b40, 0xfff2f9fa) : style(0xff829399, 0xff718295);
        const char *hint = commands ? commands[i].hint : kind == TEXT ? text_hints[i] : hints[i];
        const char *name = commands ? commands[i].name : kind == TEXT ? edits[i] : names[i];
        if (kind == BAR_MENU && commands[i].action == BAR_SHOW && desktop_shown()) {
            name = "Restore windows";
        } else if (kind == TASK && !i && slot < 0) {
            name = "Open";
        } else if (kind == TASK && slot >= 0 && commands[i].action == MAXIMIZE && windows[slot].maximized) {
            name = "Restore size";
        } else if ((kind == BACKGROUND || kind == SHORTCUT) &&
                commands[i].action == VISIBILITY && shortcuts_hidden()) {
            name = "Show icons";
        }
        label(screen, left + 16, y + 9, name, 2, ink);
        label(screen, left + width - 16 - (int)strlen(hint) * 12, y + 9, hint, 2, ink);
    }
}
