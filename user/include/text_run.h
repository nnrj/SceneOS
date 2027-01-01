#ifndef SCENE_TEXT_RUN_H
#define SCENE_TEXT_RUN_H

#include <bidi.h>
#include <cells.h>
#include <font.h>
#include <unicode.h>
#include <window.h>

/* The widest native Terminal row fits in one BiDi paragraph. */
#ifdef SCENE_TERMINAL
#define RUN_CAP BIDI_CAP
#else
#define RUN_CAP 48U
#endif
struct run_item {
    uint32_t text[CLUSTER_LIMIT];
    unsigned length, cells, column;
    uint8_t selected, level, joins, shaped;
};

struct text_run {
    unsigned x, y, font_height;
    uint32_t color, selection_ink;
    enum paragraph_direction direction;
    unsigned count;
    struct run_item items[RUN_CAP];
};

/* Each visual half-cell maps to a logical gap and its containing item.
 * The caller supplies grapheme boundaries in its own offset units. */
struct hit_row {
    unsigned used;
    uint16_t gap[RUN_CAP * 2U + 1U], offset[RUN_CAP * 2U];
};
void run_map_item(struct hit_row *hits, const struct run_item *item, unsigned before, unsigned after);
unsigned run_hit_gap(const struct hit_row *hits, unsigned x, unsigned advance);

void run_add(struct text_run *run, const uint32_t *text, size_t length, unsigned cells);
void run_flush(struct text_run *run);
/* Logical gap to display cell, after run_flush. */
unsigned run_caret(const struct text_run *run, unsigned gap);

#endif
