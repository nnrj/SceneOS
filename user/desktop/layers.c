#include "windows.h"

/* A ten-pixel shadow displaced down by six pixels, as in draw_window. */
#define LEFT 10
#define TOP 4
#define PADDING 20

/* The desktop owns the sources until the synchronous call returns. Window
 * frames include their shadows, with transparent pixels outside the shape. */
_Static_assert(WINDOWS + 3 <= SCENE_LAYER_MAX, "wallpaper, clients, panel and pointer");
int layered;
static int suspended;

void release_layers(void) {
    layered = 0;
    discard_layers();
}

void discard_layers(void) {
    suspended = 0;
    redraw = 1;
    for (int i = 0; i < WINDOWS; ++i) {
        struct window *w = &windows[i];
        if (w->layer.pixels) {
            if (scene_unmap(w->layer.pixels) < 0) {
                _Exit(9);
            }
            w->layer = (struct surface){0};
        }
    }
}

void copy_client(struct surface dst, int x, int y, const struct window *win, int top, int end) {
    const struct surface src = win->client;
    const int left = pixel_x(dst, x);
    const int base = pixel_y(dst, y) + scaled(TITLE, dst.scale);
    for (int row = pixel_y(src, top); row < pixel_y(src, end); ++row) {
        memcpy(dst.pixels + (row + base) * dst.stride + left,
            src.pixels + row * src.stride, (size_t)src.stride * sizeof(uint32_t));
    }
}

void layer_commit(struct window *w, int top, int end) {
    if (w->layer.pixels) {
        copy_client(w->layer, LEFT, TOP, w, top, end);
    }
}

static int prepare(int id) {
    struct window *w = &windows[id];
    const int width = w->client.width + PADDING;
    const int height = w->client.height + TITLE + PADDING;
    struct surface layer = canvas_at(0, width, height, screen.scale);
    const size_t bytes = (size_t)layer.stride * (size_t)layer.rows * sizeof(uint32_t);
    if (!w->layer.pixels) {
        layer.pixels = scene_map(bytes);
        w->layer = layer;
        if (!w->layer.pixels) {
            return 0;
        }
    } else if (w->layer_focus == (focus == id) && w->layer_caption == caption_state(id) &&
               w->layer_theme == window_theme &&
               w->layer_overflow == (w->overflow != 0)) {
        return 1;
    }
    w->layer_focus = focus == id;
    w->layer_caption = caption_state(id);
    w->layer_theme = window_theme;
    w->layer_overflow = w->overflow != 0;
    memset(w->layer.pixels, 0, bytes);
    draw_window(w->layer, id, LEFT, TOP);
    return 1;
}

int layer_preview(int id, struct scene_blit *image) {
    if (!prepare(id)) {
        discard_layers();
        suspended = 1;
        return 0;
    }
    const struct window *w = &windows[id];
    *image = (struct scene_blit){
        .pixels = (uintptr_t)(w->layer.pixels + pixel_y(w->layer, TOP) * w->layer.stride + pixel_x(w->layer, LEFT)),
        .width = (uint32_t)w->client.stride, .height = (uint32_t)(w->client.rows + scaled(TITLE, screen.scale)),
        .stride = (uint32_t)w->layer.stride
    };
    return 1;
}

struct batch {
    struct scene_blit layers[SCENE_LAYER_MAX];
    uint32_t count;
    int left, top, right, bottom;
};

static void append(struct batch *b, struct surface source, int x, int y) {
    source = native_surface(source);
    const int left = b->left > x ? b->left : x;
    const int top = b->top > y ? b->top : y;
    const int right = b->right < x + source.width ? b->right : x + source.width;
    const int bottom = b->bottom < y + source.height ? b->bottom : y + source.height;
    if (left >= right || top >= bottom) {
        return;
    }
    b->layers[b->count++] = (struct scene_blit){
        .pixels = (uintptr_t)(source.pixels + (top - y) * source.width + (left - x)),
        .stride = (uint32_t)source.width, .x = (uint32_t)left, .y = (uint32_t)top,
        .width = (uint32_t)(right - left), .height = (uint32_t)(bottom - top)
    };
}

int compose_layers(int x, int y, int width, int height, int panel_y, const struct surface *cursor) {
    struct batch b = {.left = x, .top = y, .right = x + width, .bottom = y + height};
    if (suspended || !background_surface().pixels) {
        return 0;
    }
    append(&b, background_surface(), 0, 0);
    for (int i = 0; i < window_count; ++i) {
        const int id = stacking[i];
        struct window *win = &windows[id];
        if (!win->ready || win->minimized) {
            continue;
        }
        if (!prepare(id)) {
            discard_layers();
            suspended = 1;
            return 0;
        }
        append(&b, win->layer, pixel_x(screen, win->x) - pixel_x(win->layer, LEFT),
            pixel_y(screen, win->y) - pixel_y(win->layer, TOP));
    }
    struct surface bar = canvas_at(screen.pixels + panel_y * screen.stride, screen.stride,
        screen.rows - panel_y, 100);
    append(&b, bar, 0, panel_y);
    if (cursor) {
        append(&b, *cursor, cursor_left(), cursor_top());
    }
    const int64_t status = scene_call(SCENE_SYS_COMPOSE, (uintptr_t)b.layers, b.count,
        (uint32_t)screen.stride, (uint32_t)screen.rows);
    if (status == -SCENE_ENODEV || status == -SCENE_ENOSYS) {
        release_layers();
        return 0;
    }
    if (status) {
        _Exit(8);
    }
    return 1;
}
