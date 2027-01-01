#ifndef SCENE_DRAW_H
#define SCENE_DRAW_H

#include <stdint.h>

struct surface {
    uint32_t *pixels;
    int width;
    int height;
    int scale;       /* percent, only for layout coordinates */
    int stride;      /* backing pixels per row */
    int rows;
    int ox, oy;      /* translation of the drawing origin in backing pixels */
};

/* Half-open edges pair with floor(pixel * 100 / scale) for hit testing.
 * Round negative positions toward positive infinity as well. */
static inline int scaled(int n, int scale) {
    return (n * scale + (n > 0 ? 99 : 0)) / 100;
}

static inline struct surface canvas_at(uint32_t *pixels, int w, int h, int scale) {
    return (struct surface){pixels, w, h, scale, scaled(w, scale), scaled(h, scale), 0, 0};
}

static inline struct surface native_surface(struct surface s) {
    return canvas_at(s.pixels, s.stride, s.rows, 100);
}

static inline int pixel_x(struct surface s, int x) {
    return !s.ox && x == s.width ? s.stride : s.ox + scaled(x, s.scale);
}

static inline int pixel_y(struct surface s, int y) {
    return !s.oy && y == s.height ? s.rows : s.oy + scaled(y, s.scale);
}

int font_init(void);
int outline_init(void);
const uint8_t *outline_mask(uint32_t scalar, int width, int height);
struct window_packet;
/* Returns the damaged logical height, or zero for a rejected packet. */
int positioned_glyph(struct surface s, const struct window_packet *p);

void box(struct surface s, int x, int y, int w, int h, uint32_t color);
void round_box(struct surface s, int x, int y, int w, int h, int radius, uint32_t color);
void label(struct surface s, int x, int y, const char *text, int scale, uint32_t color);
void sized_label(struct surface s, int x, int y, const char *text, int height, uint32_t color);
void wallpaper(struct surface s);
void pointer(struct surface s, int x, int y);

#endif
