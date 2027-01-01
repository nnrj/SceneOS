#ifndef SCENE_FONT_H
#define SCENE_FONT_H

/* Logical client pixels. Physical rounding happens at the two edges of
 * each cell in the compositor, never once per line or per font. */
#define FONT_DEFAULT 16U
#define FONT_MIN 14U
#define FONT_MAX 28U
#define FONT_STEP 2U
#define FONT_ADVANCE(height) ((height) * 3 / 4)

struct font_metrics {
    unsigned advance, height, line;
};

static inline int font_valid(unsigned height) {
    return height >= FONT_MIN && height <= FONT_MAX && height % FONT_STEP == 0;
}

static inline struct font_metrics font_metrics(unsigned height) {
    if (!font_valid(height)) {
        height = FONT_DEFAULT;
    }
    return (struct font_metrics){FONT_ADVANCE(height), height, height + 4U};
}

#endif
