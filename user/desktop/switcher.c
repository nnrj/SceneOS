#include <scene/keys.h>
#include "windows.h"

/* Keep a stable list until dismissal. A reaped slot must never select a
 * replacement process that the user has not seen. */
static int ids[WINDOWS], count, selected;
static uint64_t owners[WINDOWS];
static struct scene_plane planes[WINDOWS + 2];
static int order[WINDOWS];

int switcher_active(void) {
    return count != 0;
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
    if (!layered || !count) {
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
    const int id = index >= 0 && current() ? ids[index] : -1;
    switcher_cancel();
    if (id >= 0) {
        activate(id);
    }
}

static void step(int direction) {
    selected = (selected + direction + count) % count;
    redraw = 1;
}

int switcher_key(uint32_t code, uint32_t modifiers, int repeat) {
    if (!count) {
        if (code != SCENE_KEY_F6 || repeat || !layered || menu ||
            scene_call(SCENE_SYS_PROJECT, 0, 0, 0, 0) < WINDOWS + 2) {
            return 0;
        }
        selected = 0;
        for (int id = 0; id < WINDOWS; ++id) {
            if (available(id)) {
                if (id == focus) {
                    selected = count;
                }
                owners[count] = windows[id].pid;
                ids[count++] = id;
            }
        }
        if (count) {
            drag = -1;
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
    } else if (!repeat && (code == SCENE_KEY_TAB || code == SCENE_KEY_F6)) {
        step(modifiers & SCENE_KEY_MODIFIER_SHIFT ? -1 : 1);
    }
    return 1;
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
    const int64_t wide = (int64_t)screen.height * p->image.width;
    const int64_t tall = (int64_t)screen.width * p->image.height;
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
        label(screen, x, y + 20, "MINIMIZED", 1, app->accent);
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
        .width = (uint32_t)screen.width, .height = (uint32_t)screen.height,
        .stride = (uint32_t)screen.width};
    uint32_t pixels[32 * 32] = {0};
    pointer((struct surface){pixels, 32, 32}, 0, 0);
    planes[count + 1] = (struct scene_plane){.image = {
        .pixels = (uintptr_t)pixels, .x = (uint32_t)mx, .y = (uint32_t)my, .stride = 32,
        .width = (uint32_t)clamp(screen.width - mx, 1, 32),
        .height = (uint32_t)clamp(screen.height - my, 1, 32)
    }};
    const int64_t status = scene_call(SCENE_SYS_PROJECT, (uintptr_t)planes, (uint32_t)count + 2U,
        (uint32_t)screen.width, (uint32_t)screen.height);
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
    if (render()) {
        return 1;
    }
    switcher_cancel();
    return 0;
}
