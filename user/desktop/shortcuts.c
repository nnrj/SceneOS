#include "windows.h"
#include <font.h>
#include <scene/keys.h>

#define CONFIG "/data/ICONS.CFG"
#define STAGING "/data/ICONS.TMP"
enum { PAD = 8, WIDTH = 120, HEIGHT = 94, COUNT = APP_SETTINGS + 1 };

/* Persist cell coordinates by application, independent of the number of
 * columns on this output. The version includes the application order. */
struct cell {
    uint8_t col, row;
};
struct layout {
    char magic[8];
    struct cell at[COUNT];
    uint8_t hidden, reserved;
    uint32_t checksum;
};
_Static_assert(sizeof(struct layout) == 24U, "Icon layout changed");

static struct layout current, saved;
static int initialized, exists;
static int selected = -1, hover = -1, captured = -1, moving, target = -1;
static int start_x, start_y, last_x, last_y, last_app = -1;
static uint64_t last_time, notice_until;
static const char *notice;

static int columns(void) {
    return (screen.width - PAD * 2) / WIDTH;
}

static int rows(void) {
    return (screen.height - BAR - PAD * 2) / HEIGHT;
}

static int left(int slot) {
    return PAD + (slot % columns()) * WIDTH;
}

static int top(int slot) {
    return PAD + (slot / columns()) * HEIGHT;
}

static int occupant(const int *slots, int slot) {
    for (int i = 0; i < COUNT; ++i) {
        if (slots[i] == slot) {
            return i;
        }
    }
    return -1;
}

/* Keep every position that still fits, then place off-screen shortcuts
 * into gaps. A temporary DPI change must not rewrite the saved layout. */
static void place(int *slots) {
    for (int i = 0; i < COUNT; ++i) {
        const struct cell p = current.at[i];
        slots[i] = p.col < columns() && p.row < rows() ? p.row * columns() + p.col : -1;
    }
    int next = 0;
    for (int i = 0; i < COUNT; ++i) {
        if (slots[i] < 0) {
            while (occupant(slots, next) >= 0) {
                ++next;
            }
            slots[i] = next++;
        }
    }
}

static void select_app(int app, int hot) {
    if (app != selected || hover != hot) {
        selected = app;
        hover = hot;
        invalidate_background();
    }
}

int shortcuts_capture(void) {
    return captured >= 0;
}

void shortcuts_cancel(void) {
    if (moving) {
        redraw = 1;
    }
    moving = 0;
    captured = last_app = target = -1;
    select_app(selected, -1);
}

void shortcuts_leave(void) {
    shortcuts_cancel();
    select_app(-1, -1);
    if (notice) {
        notice = 0;
        redraw = 1;
    }
}

int shortcuts_hidden(void) {
    return current.hidden;
}

void shortcuts_toggle(void) {
    shortcuts_leave();
    current.hidden = !current.hidden;
    invalidate_background();
}

void shortcuts_arrange(void) {
    shortcuts_leave();
    current = (struct layout){.at = {
        [APP_FILES] = {0, 0}, [APP_TERMINAL] = {1, 0}, [APP_CALCULATOR] = {2, 0},
        [APP_SETTINGS] = {3, 0}, [APP_COUNTER] = {4, 0}
    }};
    memcpy(current.magic, "SCICON01", sizeof(current.magic));
    invalidate_background();
}

static int valid(void) {
    if (memcmp(saved.magic, "SCICON01", 8) || saved.hidden > 1 || saved.reserved ||
            saved.checksum != record_checksum(&saved, offsetof(struct layout, checksum))) {
        return 0;
    }
    for (int i = 0; i < COUNT; ++i) {
        const struct cell p = saved.at[i];
        if (p.col >= (1920 - 2 * PAD) / WIDTH || p.row >= (1080 - BAR - 2 * PAD) / HEIGHT) {
            return 0;
        }
        for (int j = 0; j < i; ++j) {
            if (saved.at[j].col == p.col && saved.at[j].row == p.row) {
                return 0;
            }
        }
    }
    return 1;
}

void shortcuts_init(void) {
    const int64_t revision = fs_revision();
    shortcuts_arrange();
    if (revision >= 0 && !read_record(CONFIG, &saved, sizeof(saved), revision) && valid()) {
        current = saved;
        exists = 1;
        puts("Desktop loaded icon layout");
    }
    initialized = 1;
}

void shortcuts_save(void) {
    current.checksum = record_checksum(&current, offsetof(struct layout, checksum));
    const int error = save_record(CONFIG, STAGING, &current, exists ? &saved : 0, sizeof(current));
    if (!error) {
        saved = current;
        exists = 1;
        notice = "Layout saved";
    } else if (error == SCENE_EAGAIN || error == SCENE_EEXIST) {
        notice = "Layout file changed. Not saved.";
    } else {
        notice = "Could not save layout";
    }
    notice_until = now_ns() + 2400000000ULL;
    redraw = 1;
}

void shortcuts_tick(void) {
    if (notice && now_ns() >= notice_until) {
        notice = 0;
        redraw = 1;
    }
}

static void draw_icon(struct surface dst, int app, int slot, int active, int hot) {
    const int x = left(slot), y = top(slot);
    const char *name = applications[app].name;
    const int w = (int)strlen(name) * FONT_ADVANCE(14);
    if (active || hot) {
        round_box(dst, x + 2, y, WIDTH - 4, HEIGHT - 6, 8,
            active ? 0xff8be3da : 0x74ffffff);
        round_box(dst, x + 3, y + 1, WIDTH - 6, HEIGHT - 8, 7,
            active ? 0xff255776 : 0x90325e7d);
    }
    draw_app_icon(dst, app, x + (WIDTH - 48) / 2, y + 8, 48);
    if (!active && !hot) {
        round_box(dst, x + (WIDTH - w) / 2 - 5, y + 60, w + 10, 22, 5, 0x9c0c263c);
    }
    sized_label(dst, x + (WIDTH - w) / 2, y + 64, name, 14, 0xffffffff);
}

void shortcuts_draw(struct surface dst) {
    if (!initialized || current.hidden) {
        return;
    }
    int slots[COUNT];
    place(slots);
    for (int i = 0; i < COUNT; ++i) {
        draw_icon(dst, i, slots[i], selected == i, hover == i);
    }
}

int shortcuts_overlay_visible(void) {
    return moving || notice;
}

void shortcuts_overlay(void) {
    if (moving && target >= 0) {
        draw_icon(screen, captured, target, 1, 0);
    }
    if (notice) {
        const int w = (int)strlen(notice) * 12 + 36;
        const int x = (screen.width - w) / 2, y = screen.height - BAR - 54;
        round_box(screen, x, y, w, 40, 8, 0xff102b40);
        label(screen, x + 18, y + 12, notice, 2, 0xffeffafa);
    }
}

static int pointer_slot(void) {
    if (current.hidden || mx < PAD || my < PAD) {
        return -1;
    }
    const int col = (mx - PAD) / WIDTH, row = (my - PAD) / HEIGHT;
    return col < columns() && row < rows() ? row * columns() + col : -1;
}

static int over_window(void) {
    for (int i = 0; i < window_count; ++i) {
        const struct window *w = &windows[stacking[i]];
        int x, y;
        if (w->ready && !w->minimized && frame_hit(w, &x, &y)) {
            return 1;
        }
    }
    return 0;
}

static int near_point(int x, int y) {
    return mx >= x - 4 && mx <= x + 4 && my >= y - 4 && my <= y + 4;
}

static void drop(int *slots) {
    if (target < 0 || slots[captured] == target) {
        return;
    }
    const int other = occupant(slots, target);
    if (other >= 0) {
        slots[other] = slots[captured];
    }
    slots[captured] = target;
    /* Commit the visible arrangement, including any DPI fallback cells. */
    for (int i = 0; i < COUNT; ++i) {
        current.at[i] = (struct cell){(uint8_t)(slots[i] % columns()),
            (uint8_t)(slots[i] / columns())};
    }
    invalidate_background();
}

void shortcuts_pointer(const struct scene_event *event) {
    const uint32_t down = event->changed & event->buttons;
    int slots[COUNT];
    place(slots);
    int slot = pointer_slot();
    if (captured >= 0 && over_window()) {
        slot = -1;
    }
    int app = occupant(slots, slot);
    if (app >= 0 && (mx < left(slot) + 2 || mx >= left(slot) + WIDTH - 2 ||
            my >= top(slot) + HEIGHT - 6)) {
        app = -1;
    }
    if (event->wheel || event->horizontal || (down & ~SCENE_BUTTON_LEFT)) {
        shortcuts_cancel();
    }
    if (captured >= 0) {
        if (!moving && !near_point(start_x, start_y)) {
            moving = redraw = 1;
        }
        if (moving && target != slot) {
            target = slot;
            redraw = 1;
        }
        if (event->buttons & SCENE_BUTTON_LEFT) {
            return;
        }
        const int click = !moving && app == captured && (event->changed & SCENE_BUTTON_LEFT);
        const uint64_t now = now_ns();
        const int launch_it = click && last_app == app && near_point(last_x, last_y) &&
            now - last_time <= 500000000ULL;
        if (moving && (event->changed & SCENE_BUTTON_LEFT)) {
            drop(slots);
        }
        shortcuts_cancel();
        if (launch_it) {
            open_app(app);
        } else if (click) {
            last_app = app;
            last_time = now;
            last_x = mx;
            last_y = my;
        }
        return;
    }
    if (!(down & (SCENE_BUTTON_LEFT | SCENE_BUTTON_RIGHT))) {
        select_app(selected, app);
        return;
    }
    cancel_composition();
    selection_cancel();
    focus = -1;
    notice = 0;
    redraw = 1;
    select_app(app, app);
    if (down & SCENE_BUTTON_RIGHT) {
        shortcuts_menu_open(app, mx, my);
    } else if (app >= 0) {
        captured = app;
        start_x = mx;
        start_y = my;
    } else {
        last_app = -1;
    }
}

/* Tab follows visual reading order. Arrows prefer a straight line, then
 * the closest available cell in the requested half-plane. */
static int navigate(const int *slots, uint32_t code, int reverse) {
    const int step = reverse || code == SCENE_KEY_END ? -1 : 1;
    const int total = rows() * columns();
    if (selected < 0 || code == SCENE_KEY_HOME || code == SCENE_KEY_END || code == SCENE_KEY_TAB) {
        int pos = selected >= 0 && code == SCENE_KEY_TAB ? slots[selected] : step > 0 ? -1 : 0;
        for (int i = 0; i < total; ++i) {
            pos = (pos + total + step) % total;
            const int app = occupant(slots, pos);
            if (app >= 0) {
                return app;
            }
        }
        return -1;
    }
    const int dx = (code == SCENE_KEY_RIGHT) - (code == SCENE_KEY_LEFT);
    const int dy = (code == SCENE_KEY_DOWN) - (code == SCENE_KEY_UP);
    int best = selected, score = INT32_MAX;
    for (int i = 0; i < COUNT; ++i) {
        const int x = slots[i] % columns() - slots[selected] % columns();
        const int y = slots[i] / columns() - slots[selected] / columns();
        const int along = dx * x + dy * y, across = dy * x - dx * y;
        const int distance = along * along + 4 * across * across;
        if (along > 0 && distance < score) {
            best = i;
            score = distance;
        }
    }
    return best;
}

int shortcuts_key(uint32_t code, uint32_t modifiers, int repeat) {
    if (modifiers & (SCENE_KEY_MODIFIER_ALT | SCENE_KEY_MODIFIER_CONTROL | SCENE_KEY_MODIFIER_ALTGR)) {
        return 0;
    }
    int slots[COUNT];
    place(slots);
    const int shift = (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0;
    if (code == SCENE_KEY_MENU || (shift && code == SCENE_KEY_F10)) {
        if (!repeat) {
            const int slot = selected >= 0 ? slots[selected] : 0;
            shortcuts_menu_open(selected, left(slot) + WIDTH / 2, top(slot) + HEIGHT / 2);
        }
    } else if (current.hidden) {
        return 0;
    } else if (code == SCENE_KEY_ESCAPE) {
        shortcuts_leave();
    } else if (code == SCENE_KEY_ENTER || code == SCENE_KEY_KP_ENTER) {
        if (!repeat && selected >= 0) {
            open_app(selected);
        }
    } else if (code == SCENE_KEY_HOME || code == SCENE_KEY_END ||
            code == SCENE_KEY_TAB || code == SCENE_KEY_UP || code == SCENE_KEY_DOWN ||
            code == SCENE_KEY_LEFT || code == SCENE_KEY_RIGHT) {
        select_app(navigate(slots, code, shift && code == SCENE_KEY_TAB), -1);
    } else {
        return 0;
    }
    return 1;
}
