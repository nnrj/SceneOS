#include "windows.h"

#include <scene/keys.h>

#define LEFT 164
#define MENU_X 14
#define MENU_W 336
#define ITEM 50
#define MENU_HEAD 56

int menu;
static int selected;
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

static void start_menu(void) {
    const int top = menu_top();
    const int height = MENU_HEAD + ITEM * app_count + 42;
    for (int i = 10; i > 0; i -= 2) {
        round_box(screen, MENU_X - i, top - i + 3, MENU_W + 2 * i, height + 2 * i, 16, 0x20031322);
    }
    round_box(screen, MENU_X, top, MENU_W, height, 12, style(0xff102b40, 0xff101c30));
    label(screen, MENU_X + 20, top + 20, "Applications", 2, 0xfff4f8fa);
    label(screen, MENU_X + 256, top + 23, "F1  Start", 1, 0xff9ec4d3);
    for (int i = 0; i < app_count; ++i) {
        const struct application *app = &applications[i];
        const int y = top + MENU_HEAD + ITEM * i;
        const int active = selected == i;
        round_box(screen, MENU_X + 10, y, MENU_W - 20, ITEM - 4, 8,
            active ? style(0xff295064, 0xff33506e) : style(0xff18384d, 0xff1a2d42));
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
    round_box(screen, 10, y + 9, 142, 40, 8, menu ? 0xff295064 : 0xff133145);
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
        round_box(screen, x, y + 9, width - gap, 40, 8, active ? style(0xff295064, 0xff33506e) : style(0xff183448, 0xff17293e));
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

static void toggle(void) {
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

int launcher_pointer(int x, int y, int press) {
    const int panel = y >= screen.height - BAR;
    if (panel && x >= 10 && x < 152 && press) {
        toggle();
        return 1;
    }
    if (menu) {
        if (press) {
            const int offset = y - menu_top() - MENU_HEAD;
            if (x >= MENU_X + 10 && x < MENU_X + MENU_W - 10 && offset >= 0 &&
                offset < app_count * ITEM && offset % ITEM < ITEM - 4) {
                open_app(offset / ITEM);
            } else {
                toggle();
            }
        }
        return 1;
    }
    if (press && panel && x >= LEFT) {
        struct task list[WINDOWS + PINNED];
        const int n = tasks(list);
        const int width = task_width(n);
        const int i = (x - LEFT) / width;
        if (i < n && (x - LEFT) % width < width - (width < 76 ? 4 : 10)) {
            if (list[i].id >= 0 && list[i].id == focus && windows[focus].ready) {
                minimize(focus);
            } else if (list[i].id >= 0) {
                activate(list[i].id);
            } else {
                open_app(list[i].app);
            }
            return 1;
        }
    }
    return 0;
}

int launcher_key(uint32_t code, uint32_t modifiers, int repeat) {
    if (code == SCENE_KEY_F1 || (code == SCENE_KEY_ESCAPE &&
            (modifiers & SCENE_KEY_MODIFIER_CONTROL) && !(modifiers & SCENE_KEY_MODIFIER_ALT))) {
        if (!repeat) {
            toggle();
        }
        return 1;
    }
    if (!menu) {
        return 0;
    }
    if (code == SCENE_KEY_ESCAPE) {
        toggle();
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
