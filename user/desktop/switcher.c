#include <scene/keys.h>
#include "windows.h"

/* Keep a stable list until dismissal. A reaped slot must never select a
 * replacement process that the user has not seen. */
static int ids[WINDOWS], count, selected;
static uint64_t owners[WINDOWS];
static struct scene_plane planes[WINDOWS + 2];
static int order[WINDOWS];
static int spatial, held_alt;

int switcher_active(void) {
    return count != 0;
}

int switcher_spatial(void) {
    return count && spatial;
}

void switcher_cancel(void) {
    if (count) {
        count = 0;
        redraw = 1;
    }
}

static int available(int id) {
    const struct window *w = &windows[id];
    return w->pid && w->ready && !w->closing;
}

static int current(void) {
    if (!count || (spatial && !layered)) {
        return 0;
    }
    for (int i = 0; i < count; ++i) {
        if (!available(ids[i]) || windows[ids[i]].pid != owners[i]) {
            return 0;
        }
    }
    return 1;
}

static void choose(int index) {
    const int id = index >= 0 && index < count && current() ? ids[index] : -1;
    switcher_cancel();
    if (id >= 0) {
        activate(id);
    }
}

static void step(int direction) {
    selected = (selected + direction + count) % count;
    redraw = 1;
}

int switcher_key(uint32_t code, uint32_t modifiers, int repeat, int pressed) {
    if (!pressed) {
        if (count && held_alt && code == SCENE_KEY_LEFT_ALT) {
            choose(selected);
        }
        return 0;
    }
    const int alt_tab = code == SCENE_KEY_TAB && (modifiers & SCENE_KEY_MODIFIER_ALT) &&
        !(modifiers & SCENE_KEY_MODIFIER_ALTGR);
    const int reverse = (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0;
    if (!count) {
        if (!alt_tab && code != SCENE_KEY_F7 && code != SCENE_KEY_F6) {
            return 0;
        }
        if (repeat) {
            return 1;
        }
        spatial = code == SCENE_KEY_F6;
        if (spatial && (menu || !layered ||
                scene_call(SCENE_SYS_PROJECT, 0, 0, 0, 0) < WINDOWS + 2)) {
            return 0;
        }
        held_alt = alt_tab && !(modifiers & SCENE_KEY_MODIFIER_CONTROL);
        /* Preserve F6's slot order. The ordinary picker snapshots windows
         * front to back and does not change their order until acceptance. */
        selected = -1;
        const int limit = spatial ? WINDOWS : window_count;
        for (int i = 0; i < limit; ++i) {
            const int id = spatial ? i : stacking[window_count - 1 - i];
            if (available(id)) {
                if (id == focus) {
                    selected = count;
                }
                owners[count] = windows[id].pid;
                ids[count++] = id;
            }
        }
        if (count) {
            if (selected < 0) {
                selected = !spatial && reverse ? count - 1 : 0;
            } else if (!spatial) {
                step(reverse ? -1 : 1);
            }
            menu = 0;
            taskbar_cancel();
            cancel_drag();
            cancel_composition();
            redraw = 1;
        }
        return 1;
    }
    if (code == SCENE_KEY_ESCAPE) {
        switcher_cancel();
    } else if (code == SCENE_KEY_ENTER || code == SCENE_KEY_KP_ENTER) {
        if (!repeat) {
            choose(selected);
        }
    } else if (code == SCENE_KEY_LEFT || code == SCENE_KEY_RIGHT) {
        step(code == SCENE_KEY_LEFT ? -1 : 1);
    } else if (!repeat && (code == SCENE_KEY_TAB || code == (spatial ? SCENE_KEY_F6 : SCENE_KEY_F7))) {
        step(reverse ? -1 : 1);
    }
    return 1;
}

/* A single layout for drawing and hit testing, including the short final
 * row. Four columns fit even at the minimum 640x480 workspace. */
struct tile {
    int x, y, w, h;
};

static struct tile tile_at(int i) {
    const int cols = count > 4 ? 4 : count;
    const int rows = (count + cols - 1) / cols;
    const int row_count = clamp(count - i / cols * cols, 1, cols);
    const int w = clamp((screen.width - 48) / cols, 1, 216);
    const int h = clamp((screen.height - 100) / rows, 1, 164);
    return (struct tile){
        (screen.width - row_count * w) / 2 + i % cols * w + 5,
        (screen.height - rows * h) / 2 + i / cols * h + 5, w - 10, h - 10
    };
}

void draw_thumbnail(struct bounds area, struct surface src) {
    const struct tile t = {area.x, area.y, area.width, area.height};
    const int logical_w = clamp((t.h - 52) * src.width / src.height, 1, t.w - 24);
    const int logical_h = clamp(logical_w * src.height / src.width, 1, t.h - 52);
    const int left = pixel_x(screen, t.x + (t.w - logical_w) / 2);
    const int top = pixel_y(screen, t.y + 38 + (t.h - 52 - logical_h) / 2);
    const int w = scaled(logical_w, screen.scale), h = scaled(logical_h, screen.scale);
    src = native_surface(src);
    for (int y = 0; y < h; ++y) {
        const uint32_t *line = src.pixels + y * src.height / h * src.width;
        uint32_t *dst = screen.pixels + (top + y) * screen.stride + left;
        for (int x = 0; x < w; ++x) {
            dst[x] = line[x * src.width / w];
        }
    }
}

void switcher_panel(void) {
    if (!count || spatial) {
        return;
    }
    const struct tile first = tile_at(0), last = tile_at(count - 1);
    const int bottom = last.y + last.h;
    round_box(screen, first.x - 16, first.y - 16, screen.width - 2 * first.x + 32,
        bottom - first.y + 72, 14, 0xff10273a);
    for (int i = 0; i < count; ++i) {
        const struct window *win = &windows[ids[i]];
        const struct application *app = &applications[win->app];
        const struct tile t = tile_at(i);
        if (i == selected) {
            round_box(screen, t.x - 3, t.y - 3, t.w + 6, t.h + 6, 10, 0xff7fe5c4);
        }
        round_box(screen, t.x, t.y, t.w, t.h, 7, i == selected ? 0xff295064 : 0xff1a384e);
        draw_app_icon(screen, win->app, t.x + 10, t.y + 8, 22);
        const int full = (int)strlen(app->name) * 12 <= t.w - 43;
        const int size = full ? 16 : (int)strlen(app->name) * 10 <= t.w - 43 ? 14 : 12;
        sized_label(screen, t.x + 37, t.y + (38 - size) / 2, app->name, size, 0xfff2f9fa);
        draw_thumbnail((struct bounds){t.x, t.y, t.w, t.h}, win->client);
        if (win->minimized) {
            box(screen, t.x + 11, t.y + t.h - 9, 18, 2, app->accent);
        }
    }
    const char *hint = held_alt ? "Release Alt" : "Enter to open";
    label(screen, screen.width / 2 - (int)strlen(hint) * 6, bottom + 19, hint, 2, 0xffbbd4e5);
}

/* Solve X = (left + t * dx) / (left_depth + t * dd) at the physical
 * pixel centre. Keep t as n/q through the vertical edge tests. */
static int hit(const struct scene_plane *p) {
    int px, py, w, h;
    output_position(&px, &py, &w, &h);
    const int64_t x = 2 * px + 1 - w, y = 2 * py + 1 - h;
    const int64_t dd = (int64_t)p->right_depth - p->left_depth;
    const int64_t n = x * p->left_depth - w * p->left;
    const int64_t q = w * (p->right - p->left) - x * dd;
    if (n < 0 || n >= q) {
        return 0;
    }
    const int64_t d = q * p->left_depth + n * dd;
    return y * d >= p->top * h * q && y * d < p->bottom * h * q;
}

void switcher_pointer(const struct scene_event *event) {
    redraw = 1;
    if (event->changed & event->buttons & SCENE_BUTTON_LEFT) {
        if (!spatial) {
            for (int i = 0; i < count; ++i) {
                const struct tile t = tile_at(i);
                if (mx >= t.x && mx < t.x + t.w && my >= t.y && my < t.y + t.h) {
                    choose(i);
                    return;
                }
            }
            switcher_cancel();
            return;
        }
        /* Depth ranges of successive pairs are disjoint. Within a pair
         * the left and right previews never intersect. */
        for (int i = 0; i < count; ++i) {
            if (hit(&planes[i + 1])) {
                choose(order[i]);
                return;
            }
        }
        switcher_cancel();
    } else if (event->wheel) {
        step(event->wheel > 0 ? -1 : 1);
    }
}

static int preview(int slot, int offset) {
    const int index = (selected + count + offset) % count;
    struct scene_plane *p = &planes[slot + 1];
    if (!layer_preview(ids[index], &p->image)) {
        return 0;
    }
    order[slot] = index;
    const int64_t wide = (int64_t)screen.rows * p->image.width;
    const int64_t tall = (int64_t)screen.stride * p->image.height;
    if (!offset) {
        const int half = clamp((int)(600 * wide / tall), 1, 520);
        p->left_depth = p->right_depth = 1024;
        p->right = half;
        p->left = -half;
        p->bottom = clamp((int)(half * tall / wide), 1, 600);
    } else {
        const int i = (offset < 0 ? -offset : offset) - 1;
        const int d = 1800 + 900 * i;
        const int inner = 320 + 74 * i, outer = 792 + 52 * i;
        const int a = inner * d / 1024, b = outer * (d + 450) / 1024;
        p->left_depth = (uint32_t)(offset < 0 ? d + 450 : d);
        p->right_depth = (uint32_t)(offset < 0 ? d : d + 450);
        p->left = offset < 0 ? -b : a;
        p->right = offset < 0 ? -a : b;
        const int extent = clamp((int)((outer - inner) * tall / (2 * wide)), 185, 420);
        p->bottom = extent * d / 1024;
    }
    p->top = -p->bottom;
    return 1;
}

static void backdrop(void) {
    const int cx = screen.width / 2, cy = screen.height / 2;
    const struct window *win = &windows[ids[selected]];
    const struct application *app = &applications[win->app];
    const struct scene_plane *p = &planes[1];
    const int w = cx * p->right / 1024, h = cy * p->bottom / 1024;
    for (int y = 0; y < screen.height; ++y) {
        const uint32_t light = (uint32_t)(y < cy ? y : screen.height - y) * 22U / (uint32_t)cy;
        box(screen, 0, y, screen.width, 1, 0xff0b1b30U + light * 0x010203U);
    }
    round_box(screen, cx - w - 4, cy - h - 4, w * 2 + 8, h * 2 + 8, 6, app->accent);
    const int y = screen.height / 9;
    const int x = cx - (int)strlen(app->name) * 9;
    label(screen, x, y - 10, app->name, 3, 0xfff1f7f4);
    if (win->minimized) {
        sized_label(screen, cx - 45, y + 20, "MINIMIZED", 14, app->accent);
    }
    label(screen, 30, y - 7, "Windows", 2, 0xffbbd4e5);
    const char position[] = {(char)('1' + selected), ' ', '/', ' ', (char)('0' + count), 0};
    label(screen, screen.width - 90, y - 7, position, 2, 0xffbbd4e5);
    for (int i = 0; i < count; ++i) {
        round_box(screen, cx - 12 * count + i * 24 + 3, screen.height - y - 12,
            18, 6, 3, i == selected ? app->accent : 0xff526984);
    }
    const char hint[] = "Left / Right   Enter to open   Esc to cancel";
    label(screen, cx - (int)(sizeof(hint) - 1) * 6, screen.height - y + 12, hint, 2, 0xffbbd4e5);
}

static int render(void) {
    if (!current() || !preview(0, 0)) {
        return 0;
    }
    for (int i = 1; i < count; ++i) {
        const int distance = (i + 1) / 2;
        if (!preview(i, i % 2 ? distance : -distance)) {
            return 0;
        }
    }
    backdrop();
    planes[0].image = (struct scene_blit){.pixels = (uintptr_t)screen.pixels,
        .width = (uint32_t)screen.stride, .height = (uint32_t)screen.rows,
        .stride = (uint32_t)screen.stride};
    uint32_t pixels[CURSOR_PIXELS] = {0};
    struct surface cursor = canvas_at(pixels, CURSOR_SIDE, CURSOR_SIDE, screen.scale);
    pointer(cursor, 0, 0);
    planes[count + 1] = (struct scene_plane){.image = {
        .pixels = (uintptr_t)pixels, .x = (uint32_t)pointer_x, .y = (uint32_t)pointer_y,
        .stride = (uint32_t)cursor.stride,
        .width = (uint32_t)clamp(screen.stride - pointer_x, 1, cursor.stride),
        .height = (uint32_t)clamp(screen.rows - pointer_y, 1, cursor.rows)
    }};
    const int64_t status = scene_call(SCENE_SYS_PROJECT, (uintptr_t)planes, (uint32_t)count + 2U,
        (uint32_t)screen.stride, (uint32_t)screen.rows);
    if (status == -SCENE_ENODEV || status == -SCENE_ENOSYS) {
        if (scene_call(SCENE_SYS_COMPOSE, 0, 0, 0, 0) < WINDOWS + 3) {
            release_layers();
        }
        return 0;
    }
    if (status) {
        _Exit(8);
    }
    return 1;
}

int switcher_frame(void) {
    if (!spatial) {
        if (!current()) {
            switcher_cancel();
        }
        return 0;
    }
    if (render()) {
        return 1;
    }
    switcher_cancel();
    return 0;
}
