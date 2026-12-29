#include "browser.h"
#include <cells.h>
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

static size_t previous(const char *text, size_t i) {
    if (i) {
        --i;
        while (i && ((uint8_t)text[i] & 0xc0U) == 0x80U) {
            --i;
        }
    }
    return i;
}

void paste_name(struct editor *edit, const char *add, size_t bytes) {
    const size_t end = strlen(edit->bytes);
    if (!bytes || bytes >= sizeof(edit->bytes) - end) {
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
    char *at = edit->bytes + edit->cursor;
    memmove(at + bytes, at, end - edit->cursor + 1);
    memcpy(at, add, bytes);
    edit->cursor += bytes;
}

void edit_name(struct editor *edit, const struct window_packet *event) {
    const uint32_t key = event->key;
    const char *add;
    size_t bytes = 0;
    char typed[4];
    uint32_t value;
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
    } else if (key == SCENE_SPECIAL_HOME || key == SCENE_SPECIAL_END) {
        edit->cursor = key == SCENE_SPECIAL_HOME ? 0 : end;
        return;
    } else if (key == SCENE_SPECIAL_LEFT || key == '\b') {
        edit->cursor = previous(text, pos);
        if (key == '\b') {
            memmove(text + edit->cursor, text + pos, end - pos + 1);
        }
        return;
    } else if (key == SCENE_SPECIAL_RIGHT || key == SCENE_SPECIAL_DELETE) {
        if (pos < end) {
            const size_t next = scalar(text, end, pos, &value);
            if (key == SCENE_SPECIAL_DELETE) {
                memmove(text + pos, text + next, end - next + 1);
            } else {
                edit->cursor = next;
            }
        }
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

/* Draw bounded lines with as many IPC records as needed. */
static size_t line(unsigned x, unsigned y, const char *s, size_t n, unsigned width,
        uint32_t color, int draw) {
    char packet[96];
    size_t i = 0, start = 0;
    unsigned used = 0;
    while (i < n && used < width) {
        uint32_t value;
        const size_t next = scalar(s, n, i, &value);
        const unsigned cells = cell_width(value);
        if (used + cells > width) {
            break;
        }
        if (next - start >= sizeof(packet)) {
            if (draw) {
                memcpy(packet, s + start, i - start);
                packet[i - start] = 0;
                window_text(x, y, packet, 2, color);
            }
            x += used * 12U;
            width -= used;
            used = 0;
            start = i;
        }
        used += cells;
        i = next;
    }
    if (draw && i > start) {
        memcpy(packet, s + start, i - start);
        packet[i - start] = 0;
        window_text(x, y, packet, 2, color);
    }
    return i;
}

void show_text(unsigned x, unsigned y, const char *text, unsigned cells, uint32_t color) {
    const size_t n = strlen(text);
    if (line(0, 0, text, n, cells, 0, 0) == n) {
        (void)line(x, y, text, n, cells, color, 1);
    } else {
        (void)line(x, y, text, n, cells - 2U, color, 1);
        window_text(x + (cells - 2U) * 12U, y, "..", 2, color);
    }
}

static size_t left_edge(const char *text, size_t pos, unsigned cells, unsigned *used) {
    *used = 0;
    while (pos) {
        const size_t prev = previous(text, pos);
        uint32_t value;
        (void)scalar(text, pos, prev, &value);
        const unsigned width = cell_width(value);
        if (*used + width > cells) {
            break;
        }
        *used += width;
        pos = prev;
    }
    return pos;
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
    (void)line(x, y, text + start, n - start, cells, color, 1);
}

void show_editor(const struct editor *edit) {
    unsigned used;
    const size_t start = left_edge(edit->bytes, edit->cursor, EDIT_CELLS - 1U, &used);
    const size_t total = strlen(edit->bytes) - start;
    const size_t shown = line(58, 198, edit->bytes + start, total, EDIT_CELLS, style(0xff142e40, 0xfff2f9ff), 1);
    window_fill(58U + used * 12U, 216, 10, 2, style(0xff007d76, 0xff7fe5c4));
    if (start) {
        window_text(40, 198, "<", 2, style(0xff527080, 0xffbbd4e5));
    }
    if (shown < total) {
        window_text(565, 198, ">", 2, style(0xff527080, 0xffbbd4e5));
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
            char text[48 * 4];
            size_t n = 0;
            unsigned cells = 0;
            while (offset < b->size) {
                uint32_t value;
                const size_t next = scalar(s, b->size, offset, &value);
                if (value == '\r' || value == '\n') {
                    offset = next;
                    if (value == '\r' && offset < b->size && s[offset] == '\n') {
                        ++offset;
                    }
                    break;
                }
                const unsigned width = cell_width(value);
                if (cells + width > 48U) {
                    break;
                }
                if (value == '\t') {
                    text[n++] = ' ';
                } else {
                    memcpy(text + n, s + offset, next - offset);
                    n += next - offset;
                }
                cells += width;
                offset = next;
            }
            if (draw) {
                (void)line(22, y, text, n, 48, style(0xff142e40, 0xfff2f9ff), 1);
            }
        }
    }
    return offset;
}
