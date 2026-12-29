#include <unicode.h>
#include <bidi.h>
#include <cells.h>
#include <scene.h>
#include <string.h>

#define CAPACITY 32U

/* Present only in the --programs archive. Validate every record length
 * before reading. Scalars in the packed stream need not be aligned. */
static const uint8_t *data;
static size_t left;

static int take(void *dest, size_t n) {
    if (n > left) {
        return 0;
    }
    memcpy(dest, data, n);
    data += n;
    left -= n;
    return 1;
}

static int check(void) {
    uint32_t header[3];
    if (!take(header, sizeof(header)) || memcmp(header, "UT16", 4) ||
        header[1] != 1093 || header[2] != 19965) {
        return 0;
    }
    for (unsigned i = 0; i < header[1]; ++i) {
        uint8_t n;
        uint16_t breaks;
        uint32_t text[16];
        if (!take(&n, 1) || !n || n >= 16 || !take(&breaks, 2) ||
            !take(text, sizeof(*text) * n) || (breaks >> n) != 1) {
            return 0;
        }
        struct grapheme state = {0};
        size_t prev = 0;
        for (unsigned j = 0; j < n; ++j) {
            const int boundary = (breaks >> j) & 1;
            if (grapheme_step(&state, text[j]) != boundary ||
                grapheme_previous(text, j) != prev) {
                return 0;
            }
            if (boundary) {
                if (j && grapheme_next(text + prev, n - prev) != j - prev) {
                    return 0;
                }
                prev = j;
            }
            size_t next = j;
            while (!((breaks >> next) & 1)) {
                ++next;
            }
            if (grapheme_ceil(text, n, j) != next) {
                return 0;
            }
        }
        if (grapheme_next(text + prev, n - prev) != n - prev) {
            return 0;
        }
    }
    for (unsigned i = 0; i < header[2]; ++i) {
        uint32_t text[5][CAPACITY], out[4 * CAPACITY];
        uint8_t lengths[5];
        for (unsigned j = 0; j < 5; ++j) {
            if (!take(lengths + j, 1) || lengths[j] > CAPACITY ||
                !take(text[j], sizeof(uint32_t) * lengths[j])) {
                return 0;
            }
        }
        for (unsigned j = 0; j < 5; ++j) {
            const unsigned expected = j < 3 ? 1U : 3U;
            const size_t size = unicode_nfc(text[j], lengths[j], out, 4 * CAPACITY);
            if (size != lengths[expected] || memcmp(out, text[expected], size * sizeof(*out))) {
                return 0;
            }
        }
    }
    uint32_t out[4] = {0};
    return !left && unicode_nfc(0, 0, 0, 0) == 0 &&
        unicode_nfc((uint32_t[]){0xd800}, 1, out, 4) == SIZE_MAX &&
        unicode_nfc((uint32_t[]){0xac01}, 1, out, 2) == SIZE_MAX && out[2] == 0;
}

static int verify_data(const char *path, size_t limit, int (*verify)(const uint8_t *, size_t)) {
    struct scene_stat info;
    if (stat(path, &info) || !info.size || info.size > limit) {
        return 0;
    }
    uint8_t *bytes = scene_map(info.size);
    if (!bytes) {
        return 0;
    }
    const int ok = read_resource(path, bytes, info.size) && verify(bytes, info.size) == 0;
    return scene_unmap(bytes) == 0 && ok;
}

static int verify_unicode(const uint8_t *bytes, size_t size) {
    data = bytes;
    left = size;
    const int ok = check();
    data = 0;
    return !ok;
}

int unicode_conformance(void) {
    return verify_data("/share/conform.bin", 1048576, verify_unicode);
}

int bidi_conformance(void) {
    return verify_data("/share/direction.bin", 5U * 1048576U, bidi_verify);
}
