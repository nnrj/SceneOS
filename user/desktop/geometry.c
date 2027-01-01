#include "windows.h"
#include <scene/keys.h>

enum { LEFT = SNAP_LEFT, RIGHT = SNAP_RIGHT, TOP = 4, BOTTOM = 8 };
int drag = -1;
static int edges, start_x, start_y, moved, snap_edge;
static struct bounds original, preview;
static uint64_t last_pid, last_click;

static struct bounds bounds_of(const struct window *w) {
    return (struct bounds){w->x, w->y, w->client.width, w->client.height};
}

int snap_width(int side, int available, int minimum) {
    /* Two frames meet at the centre. Keep the minimum usable width on
     * small displays even if two such clients would overlap. */
    const int left = (available - 4) / 2;
    return clamp(side == LEFT ? left : available - 4 - left, minimum, available);
}

static struct bounds snap_bounds(int side, int minimum) {
    const int width = snap_width(side, screen.width - 4, minimum);
    return (struct bounds){side == LEFT ? 2 : screen.width - width - 2,
        2, width, screen.height - TITLE - BAR - 6};
}

static void arrange_window(int id, int mode, struct bounds normal) {
    struct window *w = &windows[id];
    const struct bounds full = {2, 2, screen.width - 4, screen.height - TITLE - BAR - 6};
    const struct bounds target = !mode ? w->restore : mode == TOP ? full :
        snap_bounds(mode, w->min_width);
    if (resize_window(id, target)) {
        if (!w->maximized && !w->snapped) {
            w->restore = normal;
        }
        w->maximized = mode == TOP;
        w->snapped = mode == LEFT || mode == RIGHT ? mode : 0;
    }
}

void toggle_maximize(int id) {
    const struct window *w = &windows[id];
    arrange_window(id, w->maximized ? 0 : TOP, bounds_of(w));
}

void window_arrow(int id, uint32_t code) {
    const struct window *w = &windows[id];
    if (code == SCENE_KEY_DOWN && !w->maximized && !w->snapped) {
        minimize(id);
    } else if (w->min_width) {
        const int mode = code == SCENE_KEY_LEFT ? LEFT : code == SCENE_KEY_RIGHT ? RIGHT :
            code == SCENE_KEY_UP ? TOP : 0;
        arrange_window(id, mode, bounds_of(w));
    }
}

/* The outer border is a resize target too. A maximized caption reaches
 * the top corners, but its client area never owns the taskbar. */
int frame_hit(const struct window *w, int *x, int *y) {
    if (window_hit(w, pointer_x, pointer_y, x, y)) {
        return 1;
    }
    if (!w->min_width || my >= screen.height - BAR) {
        return 0;
    }
    if (w->maximized) {
        if (my >= w->y + TITLE || (pointer_x >= scaled(w->x, screen.scale) &&
                pointer_x < scaled(w->x, screen.scale) + w->client.stride && my >= w->y)) {
            return 0;
        }
        *x = clamp(mx - w->x, 0, w->client.width - 1);
        *y = clamp(my - w->y, 0, TITLE - 1);
        return 1;
    }
    const int px = pointer_x - scaled(w->x, screen.scale);
    const int py = pointer_y - scaled(w->y, screen.scale);
    const int border = scaled(2, screen.scale);
    const int height = scaled(TITLE, screen.scale) + w->client.rows;
    if (px < -border || px >= w->client.stride + border || py < -border || py >= height + border) {
        return 0;
    }
    *x = px < 0 ? 0 : px >= w->client.stride ? w->client.width - 1 : px * 100 / screen.scale;
    *y = py < 0 ? 0 : py >= height ? TITLE + w->client.height - 1 : py * 100 / screen.scale;
    return 1;
}

int resize_edge(const struct window *w, int x, int y) {
    if (!w->min_width || w->maximized || w->closing || w->overflow) {
        return 0;
    }
    const int right = w->client.width - x;
    const int bottom = TITLE + w->client.height - y;
    if (x >= 4 && y >= 4 && right > 4 && bottom > 4) {
        return 0;
    }
    return (x < 10 ? LEFT : right <= 10 ? RIGHT : 0) |
        (y < 10 ? TOP : bottom <= 10 ? BOTTOM : 0);
}

int resizing(void) {
    return drag < 0 ? 0 : edges;
}

void cancel_drag(void) {
    last_pid = 0;
    snap_edge = 0;
    if (drag >= 0) {
        drag = -1;
        redraw = 1;
    }
}

static int near_start(void) {
    return mx >= start_x - 4 && mx <= start_x + 4 &&
        my >= start_y - 4 && my <= start_y + 4;
}

void begin_drag(int id, int edge) {
    struct window *w = &windows[id];
    const uint64_t now = now_ns();
    if (!edge && w->min_width && last_pid == w->pid && near_start() &&
            now - last_click <= UINT64_C(500000000)) {
        cancel_drag();
        toggle_maximize(id);
        return;
    }
    last_pid = 0;
    last_click = now;
    drag = id;
    edges = edge;
    start_x = mx;
    start_y = my;
    moved = snap_edge = 0;
    original = preview = bounds_of(w);
}

/* Keep the edge opposite the pointer fixed. Allocation and client reflow
 * happen only at release, even on a stream of high-rate tablet samples. */
void move_drag(int held) {
    struct window *w = &windows[drag];
    if (focus != drag || w->closing || w->minimized) {
        cancel_drag();
        return;
    }
    if (!moved && !near_start()) {
        moved = 1;
    }
    if (edges) {
        const int dx = mx - start_x, dy = my - start_y;
        const int right = original.x + original.width;
        const int bottom = original.y + original.height;
        if (edges & LEFT) {
            preview.x = clamp(original.x + dx, 2, right - w->min_width);
            preview.width = right - preview.x;
        } else if (edges & RIGHT) {
            preview.width = clamp(original.width + dx, w->min_width, screen.width - original.x - 2);
        }
        if (edges & TOP) {
            preview.y = clamp(original.y + dy, 2, bottom - w->min_height);
            preview.height = bottom - preview.y;
        } else if (edges & BOTTOM) {
            preview.height = clamp(original.height + dy, w->min_height,
                screen.height - BAR - TITLE - original.y - 4);
        }
        if (!held && moved && resize_window(drag, preview)) {
            w->snapped = 0;
        }
        redraw = 1;
    } else if (moved) {
        if (w->maximized || w->snapped) {
            struct bounds target = w->restore;
            const int width = clamp(target.width, w->min_width, screen.width - 4);
            target.x = mx - (start_x - original.x) * width / original.width;
            target.y = my - (start_y - original.y);
            if (!resize_window(drag, target)) {
                cancel_drag();
                return;
            }
            w->maximized = w->snapped = 0;
            original = bounds_of(w);
            start_x = mx;
            start_y = my;
        }
        w->x = clamp(original.x + mx - start_x, 2, screen.width - original.width - 2);
        w->y = clamp(original.y + my - start_y, 2,
            screen.height - BAR - TITLE - original.height - 4);
        if (w->min_width) {
            snap_edge = my <= 2 ? TOP : mx <= 2 ? LEFT : mx >= screen.width - 3 ? RIGHT : 0;
            if (snap_edge) {
                preview = snap_edge == TOP ?
                    (struct bounds){2, 2, screen.width - 4, screen.height - TITLE - BAR - 6} :
                    snap_bounds(snap_edge, w->min_width);
                if (!held) {
                    arrange_window(drag, snap_edge, original);
                }
            }
        }
        redraw = 1;
    } else if (!held) {
        last_pid = w->pid;
    }
    if (!held) {
        drag = -1;
    }
}

void resize_outline(void) {
    if (resizing() || (drag >= 0 && snap_edge)) {
        paint_outline(preview);
    }
}

void paint_outline(struct bounds frame) {
    const int x = frame.x, y = frame.y;
    const int w = frame.width, h = frame.height + TITLE;
    for (int i = 0; i < 2; ++i) {
        const uint32_t color = i ? 0xff07394a : 0xff70f1cf;
        box(screen, x - i, y - i, w + 2 * i, 1, color);
        box(screen, x - i, y + h - 1 + i, w + 2 * i, 1, color);
        box(screen, x - i, y, 1, h, color);
        box(screen, x + w - 1 + i, y, 1, h, color);
    }
}

/* Draw a centred two-headed arrow along the selected axis. */
void resize_cursor(struct surface dst, int edge) {
    const int dx = (edge & LEFT) ? -1 : (edge & RIGHT) ? 1 : 0;
    const int dy = (edge & TOP) ? -1 : (edge & BOTTOM) ? 1 : 0;
    const int extent = dx && dy ? 8 : 11;
    for (int r = 2; r > 0; --r) {
        const uint32_t color = r == 2 ? 0xff091520 : 0xffffffff;
        for (int i = -extent; i <= extent; ++i) {
            const int at = i < 0 ? -i : i;
            const int arrow = at < extent - 4 ? 0 : extent - at;
            for (int j = -arrow; j <= arrow; ++j) {
                box(dst, 13 + dx * i + dy * j - r, 13 + dy * i - dx * j - r,
                    2 * r + 1, 2 * r + 1, color);
            }
        }
    }
}
