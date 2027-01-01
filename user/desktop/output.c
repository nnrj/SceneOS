#include "windows.h"
#include "exit.h"
#include <preferences.h>

#define MAX_W 1920
#define MAX_H 1080

static int width, height;
static int x100, y100;
static uint32_t *background;
int pointer_x, pointer_y;
int mx, my;
struct surface screen;

int output_fits(uint32_t scale) {
    if (scale != 100 && scale != 125 && scale != 150) {
        return 0;
    }
    const int w = width * 100 / (int)scale;
    const int h = height * 100 / (int)scale;
    if (w < 640 || h < 480) {
        return 0;
    }
    for (int i = 0; i < WINDOWS; ++i) {
        if (windows[i].open && (windows[i].client.width > w - 4 ||
                windows[i].client.height > h - TITLE - BAR - 6)) {
            return 0;
        }
    }
    return 1;
}

void output_pointer(int dx, int dy, uint32_t speed) {
    x100 = clamp(x100 + clamp(dx, -4096, 4096) * (int)speed, 0, (width - 1) * 100);
    y100 = clamp(y100 + clamp(dy, -4096, 4096) * (int)speed, 0, (height - 1) * 100);
    pointer_x = x100 / 100;
    pointer_y = y100 / 100;
    mx = clamp(pointer_x * 100 / screen.scale, 0, screen.width - 1);
    my = clamp(pointer_y * 100 / screen.scale, 0, screen.height - 1);
}

void output_absolute(int x, int y) {
    x100 = clamp(x, 0, width - 1) * 100;
    y100 = clamp(y, 0, height - 1) * 100;
    output_pointer(0, 0, 100);
}

/* A projected edge can fall between the physical pixels that share
 * one logical desktop pixel. Use the real pointer sample for picking. */
void output_position(int *x, int *y, int *w, int *h) {
    *x = x100 / 100;
    *y = y100 / 100;
    *w = width;
    *h = height;
}

/* Use the same translated origin as the cached and software window frames.
 * Inverting the global desktop first loses a pixel at fractional origins. */
int window_hit(const struct window *w, int px, int py, int *x, int *y) {
    const int scale = screen.scale;
    px -= scaled(w->x, scale);
    py -= scaled(w->y, scale);
    if (px < 0 || py < 0) {
        return 0;
    }
    *x = px * 100 / scale;
    const int title = scaled(TITLE, scale);
    *y = py < title ? py * 100 / scale : TITLE + (py - title) * 100 / scale;
    return *x < w->client.width && *y < w->client.height + TITLE;
}

/* Keep both the last committed picture and any uncommitted work visible to
 * legacy clients. Themed clients repaint from their model on the next event. */
static void migrate(struct surface dst, struct surface src) {
    for (int y = 0; y < dst.rows; ++y) {
        uint32_t *out = dst.pixels + y * dst.stride;
        const uint32_t *in = src.pixels + (y * src.rows / dst.rows) * src.stride;
        for (int x = 0; x < dst.stride; ++x) {
            out[x] = in[x * src.stride / dst.stride];
        }
    }
}

static int resize_clients(int scale) {
    struct surface next[WINDOWS] = {0};
    discard_layers();
    for (int i = 0; i < WINDOWS; ++i) {
        const struct window *w = &windows[i];
        if (!w->open) {
            continue;
        }
        next[i] = canvas_at(0, w->client.width, w->client.height, scale);
        const size_t area = (size_t)next[i].stride * (size_t)next[i].rows;
        next[i].pixels = scene_map(area * 2U * sizeof(uint32_t));
        if (!next[i].pixels) {
            for (int j = 0; j < i; ++j) {
                if (next[j].pixels && scene_unmap(next[j].pixels) < 0) {
                    _Exit(9);
                }
            }
            return SCENE_ENOMEM;
        }
    }
    for (int i = 0; i < WINDOWS; ++i) {
        struct window *w = &windows[i];
        if (w->open) {
            struct surface src = w->client, dst = next[i];
            migrate(dst, src);
            src.pixels = w->staging;
            dst.pixels += dst.stride * dst.rows;
            migrate(dst, src);
            if (scene_unmap(w->client.pixels) < 0) {
                _Exit(9);
            }
            w->client = next[i];
            w->staging = dst.pixels;
            /* Invalidate the last delivered theme even if only DPI changed. */
            if (w->themed) {
                w->theme = UINT32_MAX;
            }
        }
    }
    return 0;
}

int output_change(uint32_t scale, uint32_t theme) {
    if (!output_fits(scale) || theme > 1) {
        return SCENE_EINVAL;
    }
    if (screen.scale == (int)scale && window_theme == theme) {
        return 0;
    }
    if (screen.scale != (int)scale && resize_clients((int)scale)) {
        return SCENE_ENOMEM;
    }
    window_theme = theme;
    screen.scale = (int)scale;
    screen.width = width * 100 / screen.scale;
    screen.height = height * 100 / screen.scale;
    screen.stride = width;
    screen.rows = height;
    output_pointer(0, 0, 100);
    for (int i = 0; i < WINDOWS; ++i) {
        struct window *w = windows + i;
        if (w->open) {
            w->x = clamp(w->x, 2, screen.width - w->client.width - 2);
            w->y = clamp(w->y, 2, screen.height - BAR - TITLE - w->client.height - 4);
        }
    }
    drag = -1;
    drag_cancel();
    wallpaper(background_surface());
    redraw = 1;
    return 0;
}

int output_init(int w, int h) {
    width = clamp(w, 640, MAX_W);
    height = clamp(h, 480, MAX_H);
    const size_t area = (size_t)width * (size_t)height;
    screen.pixels = scene_map(area * 2U * sizeof(*screen.pixels));
    if (!screen.pixels) {
        return 0;
    }
    background = screen.pixels + area;
    x100 = width / 2 * 100;
    y100 = height / 2 * 100;
    return !output_change(100, 0);
}

struct surface background_surface(void) {
    return canvas_at(background, width, height, 100);
}

void paint_background(void) {
    memcpy(screen.pixels, background,
        (size_t)width * (size_t)height * sizeof(*screen.pixels));
}

/* Source, damage and destination are all in physical pixels. */
void present(struct surface src, int x, int y, int w, int h, int dest_x, int dest_y) {
    if (w <= 0 || h <= 0) {
        return;
    }
    struct scene_blit area = {
        .pixels = (uintptr_t)(src.pixels + y * src.stride + x), .stride = (uint32_t)src.stride,
        .x = (uint32_t)dest_x, .y = (uint32_t)dest_y, .width = (uint32_t)w, .height = (uint32_t)h
    };
    const int64_t result = scene_call(SCENE_SYS_PRESENT, (uintptr_t)&area, 0, 0, 0);
    if (result != 0) {
        _Exit(result == -SCENE_EIO ? DESKTOP_DISPLAY_LOST : 8);
    }
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
/* Exhaust mapping slots, leaving room for exactly one replacement. A
 * failed second allocation must not publish the first or leak its slot. */
static int pressure_test(void) {
    if (!output_fits(125)) {
        return 1;
    }
    void *slots[SCENE_REGION_COUNT];
    uint32_t *old[2];
    for (int i = 0; i < 2; ++i) {
        old[i] = scene_map(192U * 64U * 2U * sizeof(uint32_t));
        if (!old[i]) {
            return 0;
        }
        windows[i] = (struct window){.open = 1, .client = canvas_at(old[i], 192, 64, 100),
            .staging = old[i] + 192 * 64};
        old[i][0] = (uint32_t)i + 3;
        windows[i].staging[0] = (uint32_t)i + 7;
    }
    unsigned count = 0;
    while (count < SCENE_REGION_COUNT && (slots[count] = scene_map(1))) {
        ++count;
    }
    if (!count || scene_unmap(slots[--count]) < 0 || output_change(125, 1) != SCENE_ENOMEM ||
            screen.scale != 100 || window_theme || !(slots[count] = scene_map(1))) {
        return 0;
    }
    ++count;
    while (count) {
        if (scene_unmap(slots[--count]) < 0) {
            return 0;
        }
    }
    for (int i = 0; i < 2; ++i) {
        if (windows[i].client.pixels != old[i] || old[i][0] != (uint32_t)i + 3 ||
                windows[i].staging[0] != (uint32_t)i + 7) {
            return 0;
        }
    }
    if (output_change(125, 0) || output_change(100, 0)) {
        return 0;
    }
    for (int i = 0; i < 2; ++i) {
        if (windows[i].client.pixels[0] != (uint32_t)i + 3 ||
                windows[i].staging[0] != (uint32_t)i + 7 || scene_unmap(windows[i].client.pixels) < 0) {
            return 0;
        }
        windows[i] = (struct window){0};
    }
    return 1;
}

int output_test(void) {
    if (output_fits(0) || output_fits(101) || output_change(100, 2) == 0 || !pressure_test()) {
        return 0;
    }
    for (uint32_t scale = 100; scale <= 150; scale += 25) {
        if (!output_fits(scale)) {
            continue;
        }
        if (output_change(scale, 1) != 0) {
            return 0;
        }
        for (int x = 0; x < width; ++x) {
            output_absolute(x, 0);
            if (pixel_x(screen, mx) > x || pixel_x(screen, mx + 1) <= x) {
                return 0;
            }
        }
        for (int y = 0; y < height; ++y) {
            output_absolute(0, y);
            if (pixel_y(screen, my) > y || pixel_y(screen, my + 1) <= y) {
                return 0;
            }
        }
        output_absolute(width / 2, height / 2);
        if (mx != width / 2 * 100 / screen.scale || my != height / 2 * 100 / screen.scale) {
            return 0;
        }
        output_pointer(-4096, 4096, 150);
        if (mx || my != screen.height - 1) {
            return 0;
        }
        output_pointer(4096, -4096, 150);
        if (mx != screen.width - 1 || my) {
            return 0;
        }
    }
    x100 = width / 2 * 100;
    y100 = height / 2 * 100;
    return !output_change(100, 0);
}
#endif
