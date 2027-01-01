#include "windows.h"

#include <scene/keys.h>

#define LEFT 164
#define MENU_X 14
#define MENU_W 336
#define ITEM 50
#define MENU_HEAD 56

int menu;
static int selected;

enum target { NONE, START, DESKTOP, LAYOUT, PINYIN, ITEM_BASE, TASK_BASE = ITEM_BASE + 32 };
static int hover, held;
static uint64_t held_pid;
static int new_instance;
static const char *failure;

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

static int menu_top(void) {
    return screen.height - BAR - 12 - MENU_HEAD - ITEM * app_count - 42;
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
        const int offset = my - menu_top() - MENU_HEAD;
        if (mx >= MENU_X + 10 && mx < MENU_X + MENU_W - 10 && offset >= 0 &&
                offset < app_count * ITEM && offset % ITEM < ITEM - 4) {
            return ITEM_BASE + offset / ITEM;
        }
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

static void start_menu(void) {
    const int top = menu_top();
    const int height = MENU_HEAD + ITEM * app_count + 42;
    for (int i = 10; i > 0; i -= 2) {
        round_box(screen, MENU_X - i, top - i + 3, MENU_W + 2 * i, height + 2 * i, 16, 0x20031322);
    }
    round_box(screen, MENU_X, top, MENU_W, height, 12, style(0xff102b40, 0xff101c30));
    label(screen, MENU_X + 20, top + 20, "Applications", 2, 0xfff4f8fa);
    label(screen, MENU_X + 256, top + 23, "Win / F1", 1, 0xff9ec4d3);
    for (int i = 0; i < app_count; ++i) {
        const struct application *app = &applications[i];
        const int y = top + MENU_HEAD + ITEM * i;
        const int active = selected == i;
        round_box(screen, MENU_X + 10, y, MENU_W - 20, ITEM - 4, 8,
            button_color(ITEM_BASE + i, active ? style(0xff295064, 0xff33506e) :
                style(0xff18384d, 0xff1a2d42)));
        round_box(screen, MENU_X + 21, y + 8, 31, 30, 7, app->color);
        label(screen, MENU_X + 31, y + 19, app->icon, 1, 0xffffffff);
        label(screen, MENU_X + 68, y + 16, app->name, 2, 0xfff0f8fb);
        label(screen, MENU_X + 288, y + 16, "+", 2, app->accent);
    }
    label(screen, MENU_X + 20, top + height - 25,
        failure ? failure : "Enter  New window     Esc  Dismiss", 1,
        failure ? 0xffffb699 : 0xffaacbd6);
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
    label(screen, 124, y + 24, "F1", 1, 0xffabc9d5);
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
        round_box(screen, x, y + 9, width - gap, 40, 8, button_color(TASK_BASE + i,
            active ? style(0xff295064, 0xff33506e) : style(0xff183448, 0xff17293e)));
        if (compact) {
            label(screen, x + (width - 16) / 2, y + 24, app->icon, 1, app->accent);
        } else if ((size_t)(width - gap - 16) >= strlen(app->name) * 12U &&
                   (size_t)(width - gap - 42) < strlen(app->name) * 12U) {
            label(screen, x + (width - gap - (int)strlen(app->name) * 12) / 2,
                y + 22, app->name, 2, 0xffeaf3f3);
        } else {
            box(screen, x + 13, y + 23, 10, 11, app->accent);
            const int full = (size_t)(width - 42 - gap) >= strlen(app->name) * 12U;
            label(screen, x + 34, y + (full ? 22 : 25),
                (size_t)(width - 38 - gap) >= strlen(app->name) * 6U ? app->name : app->icon,
                full ? 2 : 1, 0xffeaf3f3);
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
        start_menu();
    }
}

void launcher_toggle(void) {
    cancel_composition();
    cancel_drag();
    selected = 0;
    failure = 0;
    menu = !menu;
    redraw = 1;
}

static void open_app(int app) {
    if (launch(app) < 0) {
        menu = 1;
        failure = window_count == WINDOWS ? "Window limit reached. Close one to continue." :
            "Unable to start application.";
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

void launcher_super(uint32_t code, int shift) {
    menu = 0;
    redraw = 1;
    if (code >= SCENE_KEY_1 && code <= SCENE_KEY_0) {
        choose_task(task_at((int)(code - SCENE_KEY_1)), shift);
    } else if (!shift) {
        if (code == SCENE_KEY_D) {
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
    return held != NONE;
}

void launcher_cancel(void) {
    if (held || hover) {
        held = hover = NONE;
        redraw = 1;
    }
}

/* Resolve again at release so a reaped client cannot redirect the click
 * to another PID that just inherited its slot or taskbar position. */
int launcher_pointer(const struct scene_event *e, uint32_t modifiers) {
    const int target = hit();
    if (target != hover) {
        hover = target;
        if (!held && menu && target >= ITEM_BASE && target < TASK_BASE) {
            selected = target - ITEM_BASE;
        }
        redraw = 1;
    }
    if (held) {
        if (e->buttons & SCENE_BUTTON_LEFT) {
            return 1;
        }
        const int accept = target == held && (e->changed & SCENE_BUTTON_LEFT);
        held = NONE;
        redraw = 1;
        if (!accept) {
            return 1;
        }
        if (target == START) {
            launcher_toggle();
        } else if (target >= TASK_BASE) {
            menu = 0;
            const struct task task = task_at(target - TASK_BASE);
            if ((task.id < 0 ? 0 : windows[task.id].pid) == held_pid) {
                choose_task(task, new_instance);
            }
        } else if (target >= ITEM_BASE) {
            open_app(target - ITEM_BASE);
            hover = NONE;
        } else if (target == DESKTOP) {
            show_desktop();
        } else if (target == PINYIN) {
            toggle_pinyin();
        } else if (target == LAYOUT) {
            change_layout();
        }
        return 1;
    }
    if (e->changed & e->buttons & SCENE_BUTTON_LEFT) {
        if (menu && (target < ITEM_BASE || target >= TASK_BASE) && target != START) {
            launcher_toggle();
            if (!target) {
                return 1;
            }
        }
        if (target) {
            cancel_composition();
            held = target;
            if (target >= TASK_BASE) {
                const struct task task = task_at(target - TASK_BASE);
                held_pid = task.id < 0 ? 0 : windows[task.id].pid;
                new_instance = (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0;
            }
            redraw = 1;
            return 1;
        }
    }
    return menu || my >= screen.height - BAR;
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
    if (code == SCENE_KEY_ESCAPE) {
        launcher_toggle();
    } else if (code == SCENE_KEY_UP || code == SCENE_KEY_DOWN || code == SCENE_KEY_TAB) {
        const int reverse = code == SCENE_KEY_UP ||
            (code == SCENE_KEY_TAB && (modifiers & SCENE_KEY_MODIFIER_SHIFT));
        selected = (selected + (reverse ? app_count - 1 : 1)) % app_count;
        redraw = 1;
    } else if (!repeat && (code == SCENE_KEY_ENTER || code == SCENE_KEY_KP_ENTER)) {
        open_app(selected);
    }
    return 1;
}
