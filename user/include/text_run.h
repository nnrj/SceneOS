#ifndef SCENE_TEXT_RUN_H
#define SCENE_TEXT_RUN_H

#include <cells.h>
#include <unicode.h>
#include <window.h>

/* Pack whole graphemes. The 95-byte payload can always hold one cluster
 * of up to CLUSTER_LIMIT scalars. Longer clusters use one visible marker
 * without changing the original bytes, editing boundaries or clipboard. */
struct text_run {
    unsigned x, y;
    uint32_t color;
    char text[96];
    unsigned used, cells;
};

void run_add(struct text_run *run, const uint32_t *text, size_t length, unsigned cells);
void run_flush(struct text_run *run);

#endif
