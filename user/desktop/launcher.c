#include "windows.h"

#include <scene/keys.h>

#define LEFT 164
int menu;

enum target { NONE, START, DESKTOP, LAYOUT, PINYIN, SEARCH, CLEAR, PREVIEW, CLOSE, BRIDGE,
    ITEM_BASE, TASK_BASE = ITEM_BASE + 32 };
static int hover, held;
static uint64_t held_pid;
static int new_instance;
static uint32_t held_button;
static int keyboard = -1, preview = -1, pending = -1;
static uint64_t preview_pid, hover_since;

struct task {
    int id;
    int app;
};

/* Keep pinned applications reachable even when no instances are running.
 * All other instances are listed once, in stable slot order. */
static int tasks(struct task *list) {
    int n = PINNED;
    for (int i = 0; i < PINNED; ++i) {
        list[i] = (struct task){-1, i};
    }
    for (int i = 0; i < WINDOWS; ++i) {
        const struct window *w = &windows[i];
        if (!w->pid) {
            continue;
        }
        if (w->app < PINNED && list[w->app].id < 0) {
            list[w->app].id = i;
        } else {
            list[n++] = (struct task){i, w->app};
        }
    }
    return n;
}

int show_ime_hint(void) {
    struct task list[WINDOWS + PINNED];
    return screen.width >= 760 && screen.width - 266 - LEFT >= tasks(list) * 80;
}

static int task_width(int count) {
    const int end = screen.width - (show_ime_hint() ? 266 : 146);
    return clamp((end - LEFT) / count, 1, 158);
}

static struct bounds preview_rect(int index, int count) {
    const int width = task_width(count);
    const int x = LEFT + index * width + width / 2;
    return (struct bounds){clamp(x - 116, 8, screen.width - 240), screen.height - BAR - 178, 232, 168};
}

static int preview_hit(void) {
    if (preview < 0 || menu) {
        return NONE;
    }
    struct task list[WINDOWS + PINNED];
    const struct bounds t = preview_rect(preview, tasks(list));
    if (mx < t.x || mx >= t.x + t.width || my < t.y || my >= screen.height - BAR) {
        return NONE;
    }
    /* Keep the popup reachable across the gap, without an invisible button. */
    if (my >= t.y + t.height) {
        return BRIDGE;
    }
    return mx >= t.x + t.width - 38 && my < t.y + 38 ? CLOSE : PREVIEW;
}

static int hit(void) {
    if (my >= screen.height - BAR) {
        if (mx >= screen.width - 16) {
            return DESKTOP;
        }
        if (mx >= 10 && mx < 152) {
            return START;
        }
        if (mx >= screen.width - 136 && mx < screen.width - 20 &&
                my >= screen.height - BAR + 10 && my < screen.height - 10) {
            return LAYOUT;
        }
        if (show_ime_hint() && mx >= screen.width - 258 && mx < screen.width - 146) {
            return PINYIN;
        }
        if (mx >= LEFT) {
            struct task list[WINDOWS + PINNED];
            const int n = tasks(list);
            const int width = task_width(n);
            const int i = (mx - LEFT) / width;
            if (i < n && (mx - LEFT) % width < width - (width < 76 ? 4 : 10)) {
                return TASK_BASE + i;
            }
        }
    } else if (menu) {
        const int field = start_field_hit();
        if (field) {
            return field == 2 ? CLEAR : SEARCH;
        }
        const int app = start_hit();
        return app < 0 ? NONE : ITEM_BASE + app;
    } else {
        return preview_hit();
    }
    return NONE;
}

static uint32_t button_color(int id, uint32_t base) {
    if (hover == id) {
        if (held == id) {
            return 0xff116365;
        }
        if (!held) {
            return style(0xff345a6d, 0xff405d7a);
        }
    }
    return base;
}

static void preview_panel(struct task task, int count) {
    const struct window *w = &windows[task.id];
    const struct bounds t = preview_rect(preview, count);
    const int x = t.x, y = t.y;
    round_box(screen, x - 3, y, t.width + 6, t.height + 5, 10, 0x44051930);
    round_box(screen, x, y, t.width, t.height, 9, 0xff1a384e);
    draw_app_icon(screen, task.app, x + 10, y + 8, 22);
    label(screen, x + 42, y + 12, applications[task.app].name, 2, 0xfff2f9fa);
    const int cx = x + t.width - 20;
    if (hover == CLOSE) {
        round_box(screen, cx - 16, y + 4, 32, 30, 6, held == CLOSE ? 0xff942f26 : 0xffc54337);
    }
    for (int i = -5; i <= 5; ++i) {
        box(screen, cx + i, y + 18 + i, 2, 2, 0xfff2f9fa);
        box(screen, cx + i, y + 18 - i, 2, 2, 0xfff2f9fa);
    }
    draw_thumbnail(t, w->client);
    if (w->minimized) {
        box(screen, x + 12, y + t.height - 9, 22, 2, 0xff7fe5c4);
    }
}

static int item_app(int target) {
    return target >= ITEM_BASE && target < TASK_BASE ? target - ITEM_BASE : -1;
}

void paint_launcher(int y) {
    box(screen, screen.width - 16, y + 1, 16, BAR - 1, button_color(DESKTOP, 0xff112e41));
    box(screen, screen.width - 15, y + 11, 1, BAR - 22, 0xff7f9ead);
    round_box(screen, 10, y + 9, 142, 40, 8,
        menu && held != START ? 0xff295064 : button_color(START, 0xff133145));
    for (int i = 0; i < 3; ++i) {
        box(screen, 20 + i * 7, y + 19 - i * 3, 5, 19, 0xff7fe5c4);
    }
    label(screen, 54, y + 22, "Start", 2, 0xfff2f9fa);
    sized_label(screen, 122, y + 22, "F1", 14, 0xffabc9d5);
    struct task list[WINDOWS + PINNED];
    const int n = tasks(list);
    const int width = task_width(n);
    for (int i = 0; i < n; ++i) {
        const int x = LEFT + width * i;
        const int id = list[i].id;
        const struct application *app = &applications[list[i].app];
        const int active = id >= 0 && focus == id && windows[id].ready;
        const int compact = width < 76;
        const int gap = compact ? 4 : 10;
        if (keyboard == i) {
            round_box(screen, x - 2, y + 7, width - gap + 4, 44, 10, 0xff7fe5c4);
        }
        round_box(screen, x, y + 9, width - gap, 40, 8, button_color(TASK_BASE + i,
            active ? style(0xff295064, 0xff33506e) : style(0xff183448, 0xff17293e)));
        const int space = width - gap;
        const int chars = (int)strlen(app->name);
        if (space >= 44 + chars * 10) {
            const int full = space >= 44 + chars * 12;
            draw_app_icon(screen, list[i].app, x + 9, y + 17, 24);
            sized_label(screen, x + 39, y + (full ? 21 : 22), app->name,
                full ? 16 : 14, 0xffeaf3f3);
        } else {
            draw_app_icon(screen, list[i].app, x + (space - 26) / 2, y + 16, 26);
        }
        if (id >= 0) {
            const int indicator = clamp(width - 14, 8, 48);
            box(screen, x + (width - gap - indicator) / 2, y + 46, indicator, 3,
                windows[id].overflow ? 0xffff9268 : active ? 0xff7fe5c4 : 0xff7095a7);
        }
    }
    if (screen.width >= 928 && LEFT + n * width < screen.width - 424) {
        label(screen, screen.width - 424, y + 22, "Alt+Tab  F7", 2, 0xffabc9d5);
    }
    if (menu) {
        start_panel(item_app(hover), item_app(held), hover == CLEAR, held == CLEAR);
    } else if (preview >= 0 && preview < n && list[preview].id >= 0 &&
            windows[list[preview].id].pid == preview_pid) {
        preview_panel(list[preview], n);
    }
}

void launcher_toggle(void) {
    cancel_composition();
    cancel_drag();
    taskbar_cancel();
    start_reset();
    menu = !menu;
    redraw = 1;
}

void open_app(int app) {
    taskbar_cancel();
    if (launch(app) < 0) {
        if (!menu) {
            start_reset();
        }
        menu = 1;
        start_failure(window_count == WINDOWS ? "Window limit. Close a window." : "Could not start application.");
    } else {
        menu = 0;
    }
    redraw = 1;
}

static struct task task_at(int index) {
    struct task list[WINDOWS + PINNED];
    const int n = tasks(list);
    return index >= 0 && index < n ? list[index] : (struct task){-1, -1};
}

static void choose_task(struct task task, int another) {
    if (task.app < 0) {
        return;
    }
    if (another || task.id < 0) {
        open_app(task.app);
    } else if (task.id == focus && windows[focus].ready) {
        minimize(focus);
    } else {
        activate(task.id);
    }
}

void taskbar_cancel(void) {
    if (keyboard >= 0 || preview >= 0) {
        redraw = 1;
    }
    keyboard = preview = pending = -1;
    preview_pid = 0;
}

int taskbar_preview(void) {
    return preview >= 0;
}

static uint64_t pid_for(struct task task) {
    return task.id >= 0 ? windows[task.id].pid : 0;
}

/* Bind both the keyboard selection and the hover timer to an instance.
 * Close and slot reuse must not redirect an outstanding preview action. */
static void track_task(int index, int by_key) {
    taskbar_cancel();
    if (index >= 0) {
        pending = index;
        keyboard = by_key ? index : -1;
        preview_pid = pid_for(task_at(index));
        hover_since = by_key ? 0 : now_ns();
        redraw = 1;
    }
}

void taskbar_tick(void) {
    if (pending < 0) {
        return;
    }
    const struct task task = task_at(pending);
    if (task.app < 0 || pid_for(task) != preview_pid || menu || review_active() ||
            system_active() || switcher_active() ||
            (task.id >= 0 && windows[task.id].closing)) {
        taskbar_cancel();
        return;
    }
    if (task.id >= 0 && windows[task.id].ready && preview < 0 && !held &&
            (keyboard >= 0 || now_ns() - hover_since >= 450000000ULL)) {
        preview = pending;
        redraw = 1;
    }
}

static void cycle_task(int step) {
    struct task list[WINDOWS + PINNED];
    const int n = tasks(list);
    const int from = keyboard < 0 ? (step < 0 ? 0 : -1) : keyboard;
    track_task((from + n + step) % n, 1);
}

static void context_menu(int index) {
    struct task list[WINDOWS + PINNED];
    const int n = tasks(list);
    if (index < 0 || index >= n) {
        return;
    }
    taskbar_cancel();
    launcher_cancel();
    menu = 0;
    task_menu_open(list[index].id, list[index].app, LEFT + index * task_width(n), screen.height - BAR);
}

static void show_task(struct task task, int another) {
    taskbar_cancel();
    if (task.id >= 0 && !another) {
        activate(task.id);
    } else if (task.app >= 0) {
        open_app(task.app);
    }
}

int taskbar_key(uint32_t code, uint32_t modifiers, int repeat) {
    if (keyboard < 0) {
        return 0;
    }
    const int shift = (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0;
    const struct task task = task_at(keyboard);
    if (task.app < 0 || pid_for(task) != preview_pid || code == SCENE_KEY_ESCAPE ||
            code == SCENE_KEY_F1) {
        taskbar_cancel();
        return code != SCENE_KEY_F1 && !(modifiers & SCENE_KEY_MODIFIER_CONTROL);
    }
    if (code == SCENE_KEY_RIGHT || code == SCENE_KEY_LEFT || code == SCENE_KEY_TAB) {
        cycle_task(code == SCENE_KEY_LEFT || (code == SCENE_KEY_TAB && shift) ? -1 : 1);
    } else if (code == SCENE_KEY_HOME || code == SCENE_KEY_END) {
        struct task list[WINDOWS + PINNED];
        track_task(code == SCENE_KEY_HOME ? 0 : tasks(list) - 1, 1);
    } else if (!repeat && (code == SCENE_KEY_MENU || (shift && code == SCENE_KEY_F10))) {
        context_menu(keyboard);
    } else if (!repeat && (code == SCENE_KEY_ENTER || code == SCENE_KEY_KP_ENTER ||
               code == SCENE_KEY_SPACE || code == SCENE_KEY_UP)) {
        show_task(task, shift);
    }
    return 1;
}

void launcher_super(uint32_t code, int shift) {
    menu = 0;
    if (code == SCENE_KEY_T) {
        cycle_task(shift ? -1 : 1);
        return;
    }
    taskbar_cancel();
    redraw = 1;
    if (code >= SCENE_KEY_1 && code <= SCENE_KEY_0) {
        choose_task(task_at((int)(code - SCENE_KEY_1)), shift);
    } else if (!shift) {
        if (code == SCENE_KEY_S) {
            launcher_toggle();
        } else if (code == SCENE_KEY_X) {
            task_menu_open(-1, -1, 10, screen.height - BAR);
        } else if (code == SCENE_KEY_D) {
            show_desktop();
        } else if (code == SCENE_KEY_E) {
            open_app(APP_FILES);
        } else if (code == SCENE_KEY_I) {
            open_app(APP_SETTINGS);
        } else if (code == SCENE_KEY_SPACE) {
            change_layout();
        } else if (focus >= 0 && (code == SCENE_KEY_UP || code == SCENE_KEY_DOWN ||
                   code == SCENE_KEY_LEFT || code == SCENE_KEY_RIGHT)) {
            window_arrow(focus, code);
        }
    }
}

int launcher_capture(void) {
    return held != NONE || (keyboard < 0 && preview >= 0);
}

void launcher_cancel(void) {
    if (keyboard < 0) {
        taskbar_cancel();
    }
    if (held || hover) {
        held = hover = NONE;
        redraw = 1;
    }
}

/* Resolve again at release so a reaped client cannot redirect the click
 * to another PID that just inherited its slot or taskbar position. */
int launcher_pointer(const struct scene_event *e, uint32_t modifiers) {
    const uint32_t down = e->changed & e->buttons;
    const int target = hit();
    const int on_preview = target == CLOSE || target == PREVIEW || target == BRIDGE;
    const int index = on_preview ? preview : target >= TASK_BASE ? target - TASK_BASE : -1;
    if (!held && !on_preview) {
        if (down) {
            taskbar_cancel();
        } else if (!menu && target != hover && (keyboard < 0 || index >= 0)) {
            track_task(index, 0);
        }
    }
    if (on_preview && pid_for(task_at(index)) != preview_pid) {
        taskbar_cancel();
        launcher_cancel();
        return 1;
    }
    if (target != hover) {
        hover = target;
        if (!held && menu && item_app(target) >= 0) {
            start_hover(item_app(target));
        }
        redraw = 1;
    }
    if (held) {
        if (e->buttons & held_button) {
            return 1;
        }
        const int accept = target == held && (e->changed & held_button);
        held = NONE;
        redraw = 1;
        if (!accept) {
            taskbar_cancel();
            return 1;
        }
        if (target == START) {
            launcher_toggle();
        } else if (index >= 0) {
            menu = 0;
            const struct task task = task_at(index);
            taskbar_cancel();
            if (pid_for(task) != held_pid) {
                return 1;
            }
            if (target == CLOSE) {
                request_close(task.id);
            } else if (target == PREVIEW) {
                show_task(task, 0);
            } else {
                choose_task(task, new_instance);
            }
        } else if (target >= ITEM_BASE) {
            open_app(item_app(target));
            hover = NONE;
        } else if (target == SEARCH || target == CLEAR) {
            start_field_click(target == CLEAR);
        } else if (target == DESKTOP) {
            show_desktop();
        } else if (target == PINYIN) {
            toggle_pinyin();
        } else if (target == LAYOUT) {
            change_layout();
        }
        return 1;
    }
    if (target == BRIDGE) {
        if (down) {
            taskbar_cancel();
        }
        return 1;
    }
    if (menu && e->wheel && my < screen.height - BAR) {
        start_key(e->wheel > 0 ? SCENE_KEY_UP : SCENE_KEY_DOWN, 0, 0);
        return 1;
    }
    if (down & SCENE_BUTTON_RIGHT) {
        if (menu) {
            launcher_toggle();
            if (target != START && my < screen.height - BAR) {
                return 1;
            }
        }
        if (index >= 0) {
            context_menu(index);
            return 1;
        }
        if (target == START || (my >= screen.height - BAR && !target)) {
            taskbar_cancel();
            launcher_cancel();
            task_menu_open(-1, -1, mx, my);
            return 1;
        }
        return target != NONE || my >= screen.height - BAR;
    }
    const int middle = target >= TASK_BASE && (down & SCENE_BUTTON_MIDDLE);
    if ((down & SCENE_BUTTON_LEFT) || middle) {
        if (menu && (target == NONE || target >= TASK_BASE || target == DESKTOP ||
                target == PINYIN || target == LAYOUT)) {
            launcher_toggle();
            if (!target) {
                return 1;
            }
        }
        if (target) {
            cancel_composition();
            held = target;
            held_button = middle ? SCENE_BUTTON_MIDDLE : SCENE_BUTTON_LEFT;
            if (index >= 0) {
                held_pid = pid_for(task_at(index));
                new_instance = middle || (modifiers & SCENE_KEY_MODIFIER_SHIFT);
            }
            redraw = 1;
            return 1;
        }
    }
    return menu || my >= screen.height - BAR || on_preview;
}

int launcher_key(uint32_t code, uint32_t modifiers, int repeat) {
    if (code == SCENE_KEY_F1 || (code == SCENE_KEY_ESCAPE &&
            (modifiers & SCENE_KEY_MODIFIER_CONTROL) && !(modifiers & SCENE_KEY_MODIFIER_ALT))) {
        if (!repeat) {
            launcher_toggle();
        }
        return 1;
    }
    if (!menu) {
        return 0;
    }
    start_key(code, modifiers, repeat);
    return 1;
}
