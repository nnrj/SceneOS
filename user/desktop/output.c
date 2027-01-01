#include "windows.h"
#include "exit.h"
#include <preferences.h>

#define MAX_W 1920
#define MAX_H 1080
#define BAND 64

static int width, height;
static int x100, y100;
static int source_x[MAX_W], source_y[MAX_H];
static uint32_t *background, *band;
static uint32_t current;
static int try_scaled = 1;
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
    mx = source_x[x100 / 100];
    my = source_y[y100 / 100];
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

int output_change(uint32_t scale, uint32_t theme) {
    if (!output_fits(scale) || theme > 1) {
        return SCENE_EINVAL;
    }
    if (current == scale && window_theme == theme) {
        return 0;
    }
    if (scale != 100 && !band) {
        band = scene_map((size_t)width * BAND * sizeof(*band));
        if (!band) {
            release_layers();
            band = scene_map((size_t)width * BAND * sizeof(*band));
            if (!band) {
                return SCENE_ENOMEM;
            }
        }
    }
    current = scale;
    window_theme = theme;
    screen.width = width * 100 / (int)scale;
    screen.height = height * 100 / (int)scale;
    for (int i = 0; i < width; ++i) {
        source_x[i] = i * screen.width / width;
    }
    for (int i = 0; i < height; ++i) {
        source_y[i] = i * screen.height / height;
    }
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
    wallpaper((struct surface){background, screen.width, screen.height});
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
    return (struct surface){background, screen.width, screen.height};
}

void paint_background(void) {
    memcpy(screen.pixels, background,
        (size_t)screen.width * (size_t)screen.height * sizeof(*screen.pixels));
}

static void submit(const uint32_t *src, int stride, int x, int y, int w, int h) {
    struct scene_blit area = {
        .pixels = (uintptr_t)src, .stride = (uint32_t)stride,
        .x = (uint32_t)x, .y = (uint32_t)y, .width = (uint32_t)w, .height = (uint32_t)h
    };
    const int64_t result = scene_call(SCENE_SYS_PRESENT, (uintptr_t)&area, 0, 0, 0);
    if (result != 0) {
        _Exit(result == -SCENE_EIO ? DESKTOP_DISPLAY_LOST : 8);
    }
}

/* ceil maps half-open logical edges to the exact inverse of source_x/y.
 * Keep the sampling phase fixed across cursor and partial updates. */
static int edge(int logical, int extent, int physical) {
    return (logical * physical + extent - 1) / extent;
}

void present(struct surface src, int x, int y, int w, int h, int dest_x, int dest_y) {
    if (w <= 0 || h <= 0) {
        return;
    }
    const uint32_t *base = src.pixels + y * src.width + x;
    if (current == 100) {
        submit(base, src.width, dest_x, dest_y, w, h);
        return;
    }
    if (try_scaled) {
        const struct scene_blit area = {
            .pixels = (uintptr_t)base, .stride = (uint32_t)src.width,
            .x = (uint32_t)dest_x, .y = (uint32_t)dest_y, .width = (uint32_t)w, .height = (uint32_t)h
        };
        const int64_t result = scene_call(SCENE_SYS_PRESENT_SCALED, (uintptr_t)&area,
            (uint32_t)screen.width, (uint32_t)screen.height, 0);
        if (!result) {
            return;
        }
        if (result != -SCENE_ENODEV && result != -SCENE_ENOSYS) {
            _Exit(8);
        }
        try_scaled = 0;
    }
    const int left = edge(dest_x, screen.width, width);
    const int right = edge(dest_x + w, screen.width, width);
    const int top = edge(dest_y, screen.height, height);
    const int bottom = edge(dest_y + h, screen.height, height);
    for (int start = top; start < bottom; start += BAND) {
        const int rows = clamp(bottom - start, 1, BAND);
        for (int j = 0; j < rows; ++j) {
            const uint32_t *line = base + (source_y[start + j] - dest_y) * src.width;
            uint32_t *out = band + j * (right - left);
            for (int i = left; i < right; ++i) {
                *out++ = line[source_x[i] - dest_x];
            }
        }
        submit(band, right - left, left, start, right - left, rows);
    }
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
int output_test(void) {
    if (output_fits(0) || output_fits(101) || output_change(100, 2) == 0) {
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
            if (edge(source_x[x], screen.width, width) > x ||
                edge(source_x[x] + 1, screen.width, width) <= x) {
                return 0;
            }
        }
        for (int y = 0; y < height; ++y) {
            if (edge(source_y[y], screen.height, height) > y ||
                edge(source_y[y] + 1, screen.height, height) <= y) {
                return 0;
            }
        }
        output_absolute(width / 2, height / 2);
        if (mx != source_x[width / 2] || my != source_y[height / 2]) {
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
