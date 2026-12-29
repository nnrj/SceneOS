#include <cells.h>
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
