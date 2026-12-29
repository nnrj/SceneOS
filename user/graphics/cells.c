#include <cells.h>
#include <scene/utf8.h>
#include <unicode.h>
#include <scene.h>
#include <string.h>

static uint8_t wide[65536U / 8U];
static uint32_t index[EXTRA_GLYPHS];
static unsigned glyph_count;

int read_exact(int fd, void *data, size_t size) {
    uint8_t *dest = data;
    size_t pos = 0;
    while (pos < size) {
        const int64_t count = read(fd, dest + pos, size - pos);
        if (count <= 0 || (uint64_t)count > size - pos) {
            break;
        }
        pos += (size_t)count;
    }
    return pos == size;
}

int read_resource(const char *path, void *data, size_t size) {
    const int fd = open(path, SCENE_O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    uint8_t byte;
    const int ok = read_exact(fd, data, size) && read(fd, &byte, 1U) == 0;
    return close(fd) == 0 && ok;
}

/* All clients share the same width rules. Only the compositor needs the
 * dot patterns that follow the sorted scalar/width index. */
static int read_extra(int fd, uint8_t (*rows)[32]) {
    struct {
        char magic[4];
        uint32_t total;
    } h;
    if (!read_exact(fd, &h, sizeof(h)) || memcmp(h.magic, "SG01", 4) ||
        !h.total || h.total > EXTRA_GLYPHS ||
        !read_exact(fd, index, h.total * sizeof(*index))) {
        return 0;
    }
    uint32_t previous = 0xffffU;
    for (unsigned i = 0; i < h.total; ++i) {
        const uint32_t scalar = index[i] >> 1;
        if (scalar <= previous || scalar > 0x10ffffU) {
            return 0;
        }
        previous = scalar;
    }
    const size_t bytes = h.total * sizeof(*rows);
    if (rows && !read_exact(fd, rows, bytes)) {
        return 0;
    }
    if (lseek(fd, 0, SCENE_SEEK_END) != (int64_t)(sizeof(h) + h.total * sizeof(*index) + bytes)) {
        return 0;
    }
    glyph_count = h.total;
    return 1;
}

int cells_load(uint8_t (*rows)[32]) {
    glyph_count = 0;
    if (!read_resource("/share/width.bin", wide, sizeof(wide))) {
        return 0;
    }
    const int fd = open("/share/upper.bin", SCENE_O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    const int ok = read_extra(fd, rows);
    return close(fd) == 0 && ok;
}

int extra_glyph(uint32_t scalar) {
    unsigned lo = 0, hi = glyph_count;
    while (lo < hi) {
        const unsigned mid = lo + (hi - lo) / 2U;
        const uint32_t key = index[mid] >> 1;
        if (key == scalar) {
            return (int)mid;
        }
        if (key < scalar) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return -1;
}

unsigned cell_width(uint32_t scalar) {
    if (scalar > 0xffffU) {
        const int i = extra_glyph(scalar);
        return i < 0 ? 1U : 1U + (index[i] & 1U);
    }
    if (scalar < 128U) {
        return 1U;
    }
    return 1U + ((wide[scalar / 8U] >> (scalar % 8U)) & 1U);
}

static int invisible(uint32_t c) {
    return c == 0x200cU || c == 0x200dU || (c >= 0xfe00U && c <= 0xfe0fU) ||
        (c >= 0xe0100U && c <= 0xe01efU) || (c >= 0xe0020U && c <= 0xe007fU);
}

static unsigned missing(struct glyphs *g) {
    g->count = 1;
    g->value[0] = SCENE_UTF8_INVALID;
    g->column[0] = 0;
    return 1;
}

/* Map a grapheme onto fixed cells. Compose on a display copy only.
 * Remaining nonspacing marks share the previous base. Joined pictographs
 * keep their separate bitmaps and form one indivisible editing unit. */
unsigned shape_cluster(struct glyphs *g, const uint32_t *text, size_t length) {
    if (!length || length > CLUSTER_LIMIT) {
        return missing(g);
    }
    if (length == 1 && text[0] < 128U) {
        g->count = 1;
        g->value[0] = text[0];
        g->column[0] = 0;
        return 1;
    }
    const size_t n = unicode_nfc(text, length, g->value, CLUSTER_LIMIT * 4U);
    if (n == SIZE_MAX) {
        return missing(g);
    }
    g->count = 0;
    unsigned cells = 0, base = 0, base_width = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t c = g->value[i];
        if (invisible(c)) {
            continue;
        }
        const unsigned width = cell_width(c);
        if (!cells || !nonspacing_mark(c)) {
            base = cells;
            base_width = width;
            cells += width;
        } else if (width > base_width) {
            cells += width - base_width;
            base_width = width;
        }
        if (cells > 32U) {
            return missing(g);
        }
        g->column[g->count] = (uint8_t)base;
        g->value[g->count++] = c;
    }
    return cells ? cells : missing(g);
}

unsigned cluster_width(const uint32_t *text, size_t length) {
    struct glyphs glyphs;
    return shape_cluster(&glyphs, text, length);
}
