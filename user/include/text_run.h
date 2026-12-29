#ifndef SCENE_TEXT_RUN_H
#define SCENE_TEXT_RUN_H

#include <bidi.h>
#include <cells.h>
#include <unicode.h>
#include <window.h>

/* Terminal and Files have at most 48 cells per visible row. Keep original
 * clusters together until after contextual shaping and visual placement. */
#define RUN_CAP 48U
struct run_item {
    uint32_t text[CLUSTER_LIMIT];
    unsigned length, cells, column;
    uint8_t selected, level, joins, shaped;
};

struct text_run {
    unsigned x, y;
    uint32_t color;
    enum paragraph_direction direction;
    unsigned count;
    struct run_item items[RUN_CAP];
};

void run_add(struct text_run *run, const uint32_t *text, size_t length, unsigned cells);
void run_flush(struct text_run *run);
/* Logical gap to display cell, after run_flush. */
unsigned run_caret(const struct text_run *run, unsigned gap);

#endif
