#include "browser.h"
#include <scene/keys.h>
#include <scene/utf8.h>

/* All slices begin at scalar boundaries. Reject incomplete input rather
 * than displaying or acting on a shorter path than the user typed. */
static size_t scalar(const char *text, size_t end, size_t i, uint32_t *value) {
    struct scene_utf8_stream stream = {0};
    uint32_t out[2];
    while (i < end) {
        const size_t n = scene_utf8_feed(&stream, (uint8_t)text[i++], out);
        if (n) {
            *value = n == 1U ? out[0] : SCENE_UTF8_INVALID;
            return i;
        }
    }
    *value = SCENE_UTF8_INVALID;
    return i;
}

/* Decode a full grapheme, retaining bounded display data while returning
 * the true end even for arbitrarily long combining sequences. */
static size_t cluster(const char *text, size_t end, size_t pos, uint32_t *out, size_t *length) {
    struct grapheme state = {0};
    *length = 0;
    while (pos < end) {
        uint32_t c;
        const size_t next = scalar(text, end, pos, &c);
        if (grapheme_step(&state, c) && *length) {
            break;
        }
        if (*length < CLUSTER_LIMIT) {
            out[*length] = c;
        }
        ++*length;
        pos = next;
    }
    return pos;
}

static size_t boundary(const char *text, size_t end, size_t pos, int previous) {
    struct grapheme state = {0};
    size_t last = 0;
    for (size_t i = 0; i < end;) {
        uint32_t c;
        const size_t next = scalar(text, end, i, &c);
        if (grapheme_step(&state, c)) {
            if (i >= pos) {
                return previous ? last : i;
            }
            last = i;
        }
        i = next;
    }
    return previous ? last : end;
}

/* Windows-style F2 highlights the stem of a file. Preserve the leading
 * dot in hidden names and never split a combining sequence at the suffix. */
void select_name(struct editor *edit, const char *name, int stem) {
    *edit = (struct editor){0};
    const size_t end = strlen(name);
    memcpy(edit->bytes, name, end + 1U);
    edit->cursor = end;
    if (stem && end) {
        for (size_t i = end - 1U; i; --i) {
            if (name[i] == '.' && i + 1U < end && boundary(name, end, i, 0) == i) {
                edit->cursor = i;
                break;
            }
        }
    }
}

static void replace(struct editor *edit, size_t first, size_t past, const char *add, size_t bytes) {
    const size_t end = strlen(edit->bytes);
    memmove(edit->bytes + first + bytes, edit->bytes + past, end - past + 1U);
    if (bytes) {
        memcpy(edit->bytes + first, add, bytes);
    }
    edit->anchor = edit->cursor = boundary(edit->bytes, end - (past - first) + bytes, first + bytes, 0);
}

void paste_name(struct editor *edit, const char *add, size_t bytes) {
    const size_t end = strlen(edit->bytes);
    const size_t first = edit_first(edit), past = edit_past(edit);
    if (!bytes || bytes >= sizeof(edit->bytes) - (end - (past - first))) {
        edit->invalid = 1;
        return;
    }
    for (size_t i = 0; i < bytes;) {
        uint32_t value;
        i = scalar(add, bytes, i, &value);
        if (value == SCENE_UTF8_INVALID || value < 32 || (value >= 127 && value < 160)) {
            edit->invalid = 1;
            return;
        }
    }
    replace(edit, first, past, add, bytes);
}

void edit_name(struct editor *edit, const struct window_packet *event) {
    const uint32_t key = event->key;
    const char *add;
    size_t bytes = 0;
    char typed[4];
    char *text = edit->bytes;
    const size_t end = strlen(text);
    const size_t pos = edit->cursor;
    if (event->operation == WINDOW_INSERT) {
        add = event->text;
        while (bytes < sizeof(event->text) && add[bytes]) {
            ++bytes;
        }
        if (!bytes || bytes == sizeof(event->text)) {
            edit->invalid = 1;
            return;
        }
    } else if (key == 3) {
        *edit = (struct editor){0};
        return;
    } else if (key == 1) {
        edit->anchor = 0;
        edit->cursor = end;
        return;
    } else if (key == SCENE_SPECIAL_HOME || key == SCENE_SPECIAL_END ||
            key == SCENE_SPECIAL_LEFT || key == SCENE_SPECIAL_RIGHT) {
        const int extend = event->x & SCENE_KEY_MODIFIER_SHIFT;
        if (key == SCENE_SPECIAL_HOME || key == SCENE_SPECIAL_END) {
            edit->cursor = key == SCENE_SPECIAL_HOME ? 0 : end;
        } else if (!extend && edit->anchor != pos) {
            edit->cursor = key == SCENE_SPECIAL_LEFT ? edit_first(edit) : edit_past(edit);
        } else {
            edit->cursor = key == SCENE_SPECIAL_LEFT ? boundary(text, end, pos, 1) :
                boundary(text, end, pos + 1U, 0);
        }
        if (!extend) {
            edit->anchor = edit->cursor;
        }
        return;
    } else if (key == '\b' || key == SCENE_SPECIAL_DELETE) {
        size_t first = edit_first(edit), past = edit_past(edit);
        if (first == past) {
            if (key == '\b') {
                first = boundary(text, end, pos, 1);
            } else {
                past = boundary(text, end, pos + 1U, 0);
            }
        }
        replace(edit, first, past, 0, 0);
        return;
    } else {
        if (key < 32 || (key >= 127 && key < 160) || key > 0x10ffffU) {
            return;
        }
        add = typed;
        bytes = scene_text_input_encode_utf8(key, (uint8_t *)typed, sizeof(typed));
    }
    paste_name(edit, add, bytes);
}

/* Pack whole clusters, even when a row crosses several TEXT messages. */
static size_t line(unsigned x, unsigned y, const char *s, size_t n, unsigned width,
        uint32_t color, int draw, struct editor *edit, unsigned *caret) {
    struct text_run run = {.x = x, .y = y, .color = color, .selection_ink = 0xffffffffU};
    const size_t offset = edit ? (size_t)(s - edit->bytes) : 0;
    unsigned offsets[RUN_CAP + 1U];
    unsigned gap = 0;
    size_t i = 0;
    unsigned used = 0;
    while (i < n && used < width) {
        uint32_t values[CLUSTER_LIMIT];
        size_t length;
        const size_t next = cluster(s, n, i, values, &length);
        const unsigned cells = cluster_width(values, length);
        if (used + cells > width) {
            break;
        }
        if (draw) {
            run_add(&run, values, length, cells);
            if (edit) {
                offsets[run.count - 1U] = (unsigned)(offset + i);
                run.items[run.count - 1U].selected = offset + i >= edit_first(edit) &&
                    offset + i < edit_past(edit);
                gap += offset + i < edit->cursor;
            }
        }
        used += cells;
        i = next;
    }
    if (draw) {
        run_flush(&run);
        if (edit) {
            edit->hits.used = 0;
            edit->hits.gap[0] = (uint16_t)offset;
            offsets[run.count] = (unsigned)(offset + i);
            for (unsigned j = 0; j < run.count; ++j) {
                run_map_item(&edit->hits, &run.items[j], offsets[j], offsets[j + 1U]);
            }
            *caret = run_caret(&run, gap);
        }
    }
    return i;
}

void show_text(unsigned x, unsigned y, const char *text, unsigned cells, uint32_t color) {
    const size_t n = strlen(text);
    if (line(0, 0, text, n, cells, 0, 0, 0, 0) == n) {
        (void)line(x, y, text, n, cells, color, 1, 0, 0);
    } else {
        (void)line(x, y, text, n, cells - 2U, color, 1, 0, 0);
        window_text(x + (cells - 2U) * 12U, y, "..", 2, color);
    }
}

static size_t left_edge(const char *text, size_t pos, unsigned cells, unsigned *used) {
    size_t start = 0;
    *used = 0;
    for (size_t i = 0; i < pos;) {
        uint32_t values[CLUSTER_LIMIT];
        size_t length;
        i = cluster(text, pos, i, values, &length);
        *used += cluster_width(values, length);
        while (*used > cells) {
            start = cluster(text, pos, start, values, &length);
            *used -= cluster_width(values, length);
        }
    }
    return start;
}

void show_tail(unsigned x, unsigned y, const char *text, unsigned cells, uint32_t color) {
    const size_t n = strlen(text);
    unsigned used;
    size_t start = left_edge(text, n, cells, &used);
    if (start) {
        window_text(x, y, "..", 2, color);
        x += 24U;
        start = left_edge(text, n, cells - 2U, &used);
    }
    (void)line(x, y, text + start, n - start, cells, color, 1, 0, 0);
}

void show_editor(struct editor *edit, int address) {
    unsigned used;
    const unsigned cells = address ? ADDRESS_CELLS : EDIT_CELLS;
    const unsigned x = address ? ADDRESS_X : FIELD_X, y = address ? 16U : 198U;
    const size_t start = left_edge(edit->bytes, edit->cursor, cells - 1U, &used);
    const size_t total = strlen(edit->bytes) - start;
    const size_t shown = line(x, y, edit->bytes + start, total, cells,
        style(0xff142e40, 0xfff2f9ff), 1, edit, &used);
    window_fill(x + used * 12U, y + 18, 10, 2, style(0xff007d76, 0xff7fe5c4));
    if (start) {
        window_text(x - 15, y, "<", 2, style(0xff527080, 0xffbbd4e5));
    }
    if (shown < total) {
        window_text(x + (cells + 1U) * 12U, y, ">", 2, style(0xff527080, 0xffbbd4e5));
    }
}

/* Show binary/control-heavy inputs in hex. A partial last character at the
 * preview limit never crosses into a new read. */
int binary_data(const struct browser *b) {
    const char *s = (const char *)b->preview;
    for (size_t i = 0; i < b->size;) {
        uint32_t value;
        i = scalar(s, b->size, i, &value);
        if (value == SCENE_UTF8_INVALID || (value < 32 && value != '\n' &&
            value != '\r' && value != '\t') || (value >= 127 && value < 160)) {
            return 1;
        }
    }
    return 0;
}

size_t show_page(const struct browser *b, size_t offset, int draw) {
    const char *s = (const char *)b->preview;
    const unsigned rows = b->mode == REMOVE ? 11U : b->mode == REVIEW ? 9U : PREVIEW_ROWS;
    for (unsigned row = 0; row < rows && offset < b->size; ++row) {
        const unsigned y = b->mode == REMOVE ? 62U + row * 20U : 86U + row * 23U;
        if (b->binary) {
            static const char hex[] = "0123456789ABCDEF";
            char text[49] = {0};
            for (unsigned j = 0; j < 16 && offset < b->size; ++j) {
                const unsigned v = b->preview[offset++];
                text[j * 3U] = hex[v >> 4];
                text[j * 3U + 1] = hex[v & 15U];
                text[j * 3U + 2] = ' ';
            }
            if (draw) {
                window_text(22, y, text, 2, style(0xff194a59, 0xffbbd4e5));
            }
        } else {
            struct text_run run = {.x = 22, .y = y, .color = style(0xff142e40, 0xfff2f9ff),
                .direction = BIDI_AUTO};
            unsigned cells = 0;
            while (offset < b->size) {
                uint32_t values[CLUSTER_LIMIT];
                size_t length;
                const size_t next = cluster(s, b->size, offset, values, &length);
                if (values[0] == '\r' || values[0] == '\n') {
                    offset = next;
                    break;
                }
                if (values[0] == '\t') {
                    values[0] = ' ';
                }
                const unsigned width = cluster_width(values, length);
                if (cells + width > 48U) {
                    break;
                }
                if (draw) {
                    run_add(&run, values, length, width);
                }
                cells += width;
                offset = next;
            }
            if (draw) {
                run_flush(&run);
            }
        }
    }
    return offset;
}
