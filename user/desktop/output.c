#include "windows.h"
#include "exit.h"
#include <preferences.h>

#define MAX_W 1920
#define MAX_H 1080

static int width, height;
static int x100, y100;
static uint32_t *background;
static int background_dirty;

void invalidate_background(void) {
    background_dirty = redraw = 1;
}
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
        const struct window *win = &windows[i];
        if (win->open && ((win->min_width ? win->min_width : win->client.width) > w - 4 ||
                (win->min_height ? win->min_height : win->client.height) > h - TITLE - BAR - 6)) {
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

static void drop_background(void) {
    if (background && scene_unmap(background) < 0) {
        _Exit(9);
    }
    background = 0;
    redraw = 1;
}

static void cache_background(void) {
    if (!background) {
        background = scene_map((size_t)width * (size_t)height * sizeof(uint32_t));
    }
    invalidate_background();
}

void restore_caches(void) {
    if (!background) {
        cache_background();
    }
    if (layered) {
        discard_layers();
    }
}

uint32_t *client_buffer(size_t area) {
    const size_t bytes = area * 2U * sizeof(uint32_t);
    uint32_t *p = scene_map(bytes);
    if (!p) {
        discard_layers();
        p = scene_map(bytes);
    }
    if (!p && background) {
        drop_background();
        p = scene_map(bytes);
    }
    return p;
}

/* Large windows leave too little room for a second full-screen allocation
 * under the per-process budget. Reserve room for further drags up to the
 * work area, falling back to the requested size when necessary. */
static void reserve(struct surface *s, size_t *capacity) {
    const size_t area = (size_t)s->stride * (size_t)s->rows;
    const size_t largest = (size_t)(width - 4) * (size_t)(height - TITLE - BAR - 6);
    *capacity = area;
    if (area > largest / 2U && area < largest) {
        s->pixels = client_buffer(largest);
        if (s->pixels) {
            *capacity = largest;
            return;
        }
    }
    s->pixels = client_buffer(area);
}

/* A new size starts with the committed image cropped to its upper left,
 * never pending commands from the previous geometry. Copy in safe row
 * order when reusing the same backing allocation. */
static void install(struct window *w, struct surface dst, size_t capacity) {
    const struct surface src = w->client;
    const uint32_t paper = src.pixels[0];
    const int rows = src.rows < dst.rows ? src.rows : dst.rows;
    const int cols = src.stride < dst.stride ? src.stride : dst.stride;
    for (int i = 0; i < rows; ++i) {
        const int y = dst.stride > src.stride ? rows - 1 - i : i;
        memmove(dst.pixels + y * dst.stride, src.pixels + y * src.stride,
            (size_t)cols * sizeof(uint32_t));
    }
    if (dst.pixels != src.pixels && scene_unmap(src.pixels) < 0) {
        _Exit(9);
    }
    struct surface pixels = native_surface(dst);
    box(pixels, cols, 0, dst.stride - cols, rows, paper);
    box(pixels, 0, rows, dst.stride, dst.rows - rows, paper);
    w->client = dst;
    w->capacity = capacity;
    w->staging = dst.pixels + capacity;
    memcpy(w->staging, dst.pixels, (size_t)dst.rows * (size_t)dst.stride * sizeof(uint32_t));
    notify_resize(w);
}

int resize_window(int id, struct bounds target) {
    struct window *w = &windows[id];
    if (!w->min_width || !w->ready || w->closing || w->overflow || w->count >= EVENT_LIMIT) {
        return 0;
    }
    target.width = clamp(target.width, w->min_width, screen.width - 4);
    target.height = clamp(target.height, w->min_height, screen.height - TITLE - BAR - 6);
    if (w->client.width != target.width || w->client.height != target.height) {
        struct surface dst = canvas_at(0, target.width, target.height, screen.scale);
        const size_t area = (size_t)dst.stride * (size_t)dst.rows;
        size_t capacity = w->capacity;
        discard_layers();
        if (area > capacity || area < capacity / 2U) {
            reserve(&dst, &capacity);
        }
        if (!dst.pixels) {
            if (area > w->capacity) {
                return 0;
            }
            dst.pixels = w->client.pixels;
            capacity = w->capacity;
        }
        install(w, dst, capacity);
        if (!background) {
            cache_background();
        }
    }
    w->x = clamp(target.x, 2, screen.width - target.width - 2);
    w->y = clamp(target.y, 2, screen.height - BAR - TITLE - target.height - 4);
    redraw = 1;
    return 1;
}

static int resize_clients(int scale) {
    const int max_w = width * 100 / scale - 4;
    const int max_h = height * 100 / scale - TITLE - BAR - 6;
    struct surface next[WINDOWS] = {0};
    size_t capacities[WINDOWS] = {0};
    int error = 0;
    discard_layers();
    for (int i = 0; i < WINDOWS; ++i) {
        const struct window *w = &windows[i];
        if (!w->open) {
            continue;
        }
        const int sw = w->maximized ? max_w : w->snapped ?
            snap_width(w->snapped, max_w, w->min_width) : clamp(w->client.width, 0, max_w);
        const int sh = w->maximized || w->snapped ? max_h : clamp(w->client.height, 0, max_h);
        next[i] = canvas_at(0, sw, sh, scale);
        const size_t area = (size_t)next[i].stride * (size_t)next[i].rows;
        if (w->min_width && w->ready && !w->closing) {
            if (w->count >= EVENT_LIMIT || w->overflow) {
                error = SCENE_EBUSY;
                break;
            }
            if (area <= w->capacity) {
                next[i].pixels = w->client.pixels;
                capacities[i] = w->capacity;
            } else {
                reserve(&next[i], &capacities[i]);
            }
        } else {
            if (sw != w->client.width || sh != w->client.height) {
                error = SCENE_EBUSY;
                break;
            }
            next[i].pixels = client_buffer(area);
        }
        if (!next[i].pixels) {
            error = SCENE_ENOMEM;
            break;
        }
    }
    if (error) {
        for (int i = 0; i < WINDOWS; ++i) {
            if (next[i].pixels && next[i].pixels != windows[i].client.pixels &&
                    scene_unmap(next[i].pixels) < 0) {
                _Exit(9);
            }
        }
        return error;
    }
    for (int i = 0; i < WINDOWS; ++i) {
        struct window *w = &windows[i];
        if (capacities[i]) {
            install(w, next[i], capacities[i]);
        } else if (w->open) {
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
            w->capacity = (size_t)dst.stride * (size_t)dst.rows;
        }
        /* Invalidate the last delivered theme even if only DPI changed. */
        if (w->open && w->themed) {
            w->theme = UINT32_MAX;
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
    if (screen.scale != (int)scale) {
        const int error = resize_clients((int)scale);
        if (error) {
            return error;
        }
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
            if (w->snapped) {
                w->x = w->snapped == SNAP_LEFT ? 2 : screen.width - w->client.width - 2;
            }
            w->x = clamp(w->x, 2, screen.width - w->client.width - 2);
            w->y = clamp(w->y, 2, screen.height - BAR - TITLE - w->client.height - 4);
        }
    }
    cancel_drag();
    system_cancel();
    control_cancel();
    shortcuts_leave();
    taskbar_cancel();
    selection_cancel();
    drag_cancel();
    cache_background();
    redraw = 1;
    return 0;
}

int output_init(int w, int h) {
    width = clamp(w, 640, MAX_W);
    height = clamp(h, 480, MAX_H);
    const size_t area = (size_t)width * (size_t)height;
    screen.pixels = scene_map(area * sizeof(*screen.pixels));
    if (!screen.pixels) {
        return 0;
    }
    x100 = width / 2 * 100;
    y100 = height / 2 * 100;
    return !output_change(100, 0);
}

struct surface background_surface(void) {
    if (background && background_dirty) {
        struct surface dst = screen;
        dst.pixels = background;
        wallpaper(native_surface(dst));
        shortcuts_draw(dst);
        background_dirty = 0;
    }
    return canvas_at(background, width, height, 100);
}

void paint_background(void) {
    if (!background) {
        wallpaper(native_surface(screen));
        shortcuts_draw(screen);
        return;
    }
    memcpy(screen.pixels, background_surface().pixels,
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
    /* Take the optional wallpaper out of the available slot count. */
    drop_background();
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
