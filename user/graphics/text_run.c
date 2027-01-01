#include <text_run.h>
#include <scene/utf8.h>
#include "joining.h"

void run_map_item(struct hit_row *hits, const struct run_item *item, unsigned before, unsigned after) {
    const unsigned col = item->column * 2U, span = item->cells * 2U;
    for (unsigned i = 0; i < span; ++i) {
        const int forward = (i >= item->cells) != ((item->level & 1U) != 0);
        hits->offset[col + i] = (uint16_t)before;
        hits->gap[col + i] = (uint16_t)(forward ? after : before);
    }
    if (col + span > hits->used) {
        hits->used = col + span;
        hits->gap[hits->used] = (uint16_t)((item->level & 1U) ? before : after);
    }
}

unsigned run_hit_gap(const struct hit_row *hits, unsigned x, unsigned advance) {
    const unsigned half = x * 2U / advance;
    return hits->gap[half < hits->used ? half : hits->used];
}

void run_add(struct text_run *run, const uint32_t *text, size_t length, unsigned cells) {
    if (run->count == RUN_CAP) {
        return;
    }
    struct run_item *item = &run->items[run->count++];
    if (!length || length > CLUSTER_LIMIT) {
        item->text[0] = SCENE_UTF8_INVALID;
        item->length = item->cells = 1;
    } else {
        memcpy(item->text, text, length * sizeof(*text));
        item->length = (unsigned)length;
        item->cells = cells;
    }
}

static void layout(struct text_run *run, struct bidi_line *line) {
    /* Resolve one representative per grapheme. Never let explicit direction
     * controls in commands, file names or previews hide or invert content.
     * Their named Unifont boxes remain in the original cluster data. */
    uint32_t anchors[RUN_CAP];
    for (unsigned i = 0; i < run->count; ++i) {
        anchors[i] = bidi_anchor(run->items[i].text[0]);
    }
    if (!bidi_resolve(anchors, run->count, run->direction, line) || line->count != run->count) {
        line->count = (uint8_t)run->count;
        for (unsigned i = 0; i < run->count; ++i) {
            line->order[i] = (uint8_t)i;
            line->level[i] = 0;
        }
    }
    unsigned column = 0;
    for (unsigned i = 0; i < line->count; ++i) {
        const uint8_t logical = line->order[i];
        struct run_item *item = &run->items[logical];
        item->column = column;
        column += item->cells;
        item->level = line->level[logical];
        if (item->level & 1U) {
            const uint32_t flipped = bidi_mirror(item->text[0]);
            if (cell_width(flipped) == cell_width(item->text[0])) {
                item->text[0] = flipped;
            }
        }
    }
    contextual_forms(run);
}

static void highlight(const struct text_run *run, const struct bidi_line *line, struct font_metrics f) {
    for (unsigned i = 0; i < line->count;) {
        const struct run_item *item = &run->items[line->order[i++]];
        if (item->selected) {
            unsigned span = item->cells;
            while (i < line->count && run->items[line->order[i]].selected) {
                span += run->items[line->order[i++]].cells;
            }
            window_fill(run->x + item->column * f.advance, run->y, span * f.advance, f.height + 2U, 0xff275573);
        }
    }
}

static void send_glyph(const struct text_run *run, const struct run_item *item, struct font_metrics f) {
    const int sized = f.height != FONT_DEFAULT;
    struct window_packet packet = {.operation = sized ? WINDOW_GLYPH_SIZE : WINDOW_GLYPH,
        .x = run->x + item->column * f.advance, .y = run->y, .width = item->shaped,
        .height = item->joins | (sized ? f.height << 8 : 0), .key = item->length, .color = run->color};
    _Static_assert(sizeof(item->text) <= sizeof(packet.text), "Glyph message too small");
    memcpy(packet.text, item->text, item->length * sizeof(*item->text));
    window_send(&packet);
}

static void send_text(const struct text_run *run, unsigned x, const char *text, struct font_metrics f) {
    if (f.height == FONT_DEFAULT) {
        window_text(x, run->y, text, 2, run->color);
    } else {
        window_text_size(x, run->y, text, f.height, run->color);
    }
}

/* Layout precedes packetization. Arabic forms use positioned glyphs and
 * combining marks, other graphemes use the existing UTF-8 TEXT protocol. */
void run_flush(struct text_run *run) {
    if (!run->count) {
        return;
    }
    struct bidi_line line;
    layout(run, &line);
    const struct font_metrics f = font_metrics(run->font_height);
    highlight(run, &line, f);
    char text[96];
    size_t used = 0;
    unsigned x = run->x;
    const uint32_t ink = run->color;
    for (unsigned i = 0; i < line.count; ++i) {
        const struct run_item *item = &run->items[line.order[i]];
        uint8_t bytes[CLUSTER_LIMIT * 4U];
        _Static_assert(sizeof(bytes) < sizeof(text), "Cluster must fit one TEXT packet");
        size_t n = 0;
        if (!item->shaped) {
            for (unsigned j = 0; j < item->length; ++j) {
                n += scene_text_input_encode_utf8(item->text[j], bytes + n, sizeof(bytes) - n);
            }
        }
        const uint32_t color = item->selected && run->selection_ink ? run->selection_ink : ink;
        if (used && (item->shaped || used + n >= sizeof(text) || color != run->color)) {
            text[used] = 0;
            send_text(run, x, text, f);
            used = 0;
        }
        run->color = color;
        if (item->shaped) {
            send_glyph(run, item, f);
        } else {
            if (!used) {
                x = run->x + item->column * f.advance;
            }
            memcpy(text + used, bytes, n);
            used += n;
        }
    }
    if (used) {
        text[used] = 0;
        send_text(run, x, text, f);
    }
    run->color = ink;
}

unsigned run_caret(const struct text_run *run, unsigned gap) {
    if (!run->count) {
        return 0;
    }
    const int end = gap >= run->count;
    const struct run_item *item = &run->items[end ? run->count - 1U : gap];
    return item->column + (end != (int)(item->level & 1U) ? item->cells : 0U);
}
