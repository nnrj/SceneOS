#ifndef SCENE_DRAW_H
#define SCENE_DRAW_H

#include <stdint.h>

struct surface {
    uint32_t *pixels;
    int width;
    int height;
};

int font_init(void);
int outline_init(void);
const uint8_t *outline_mask(uint32_t scalar, int width, int height);
struct window_packet;
int positioned_glyph(struct surface s, const struct window_packet *p);

void box(struct surface s, int x, int y, int w, int h, uint32_t color);
void round_box(struct surface s, int x, int y, int w, int h, int radius, uint32_t color);
void label(struct surface s, int x, int y, const char *text, int scale, uint32_t color);
void wallpaper(struct surface s);
void pointer(struct surface s, int x, int y);

#endif
