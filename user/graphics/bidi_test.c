#include <bidi.h>
#include <string.h>

/* Packed BidiTest and BidiCharacterTest. A zero tag replaces the expected
 * levels and order. Bits 0..2 select the directions, bits 3..4 encode an
 * optional expected paragraph level for the scalar tests. */
int bidi_verify(const uint8_t *bytes, size_t size) {
    static const enum paragraph_direction hints[] = {BIDI_AUTO, BIDI_LTR, BIDI_RTL};
    uint32_t alphabet[256], text[BIDI_CAP];
    uint32_t expected;
    if (size < 9 || memcmp(bytes, "BD16", 4)) {
        return -1;
    }
    memcpy(&expected, bytes + 4, sizeof(expected));
    const size_t symbols = bytes[8];
    size_t pos = 9 + symbols * sizeof(uint32_t);
    if (expected != 861948 || !symbols || pos > size) {
        return -1;
    }
    memcpy(alphabet, bytes + 9, pos - 9);
    const uint8_t *levels = 0, *order = 0;
    size_t n = 0, visible = 0;
    int checked = 0;
    while (pos < size) {
        const unsigned tag = bytes[pos++];
        if (!tag) {
            if (pos == size) {
                return -1;
            }
            n = bytes[pos++];
            if (!n || n > BIDI_CAP || n > size - pos) {
                return -1;
            }
            levels = bytes + pos;
            pos += n;
            visible = 0;
            for (size_t i = 0; i < n; ++i) {
                visible += levels[i] != BIDI_REMOVED;
            }
            if (visible > size - pos) {
                return -1;
            }
            order = bytes + pos;
            pos += visible;
            continue;
        }
        if (!n || n > size - pos || !(tag & 7) || tag > 31) {
            return -1;
        }
        for (size_t i = 0; i < n; ++i) {
            const uint8_t code = bytes[pos++];
            if (code >= symbols) {
                return -1;
            }
            text[i] = alphabet[code];
        }
        for (unsigned h = 0; h < 3; ++h) {
            if ((tag >> h) & 1U) {
                struct bidi_line result;
                if (++checked > (int)expected || !bidi_resolve(text, n, hints[h], &result) ||
                    ((tag & 8) && result.base != (tag >> 4)) ||
                    result.count != visible || memcmp(result.level, levels, n) ||
                    memcmp(result.order, order, visible)) {
                    return checked;
                }
            }
        }
    }
    struct bidi_line result;
    if (checked != (int)expected || !bidi_resolve(0, 0, BIDI_AUTO, &result) || result.count ||
        bidi_resolve((uint32_t[]){0xd800}, 1, BIDI_AUTO, &result) ||
        bidi_resolve((uint32_t[]){10, 'a'}, 2, BIDI_LTR, &result) ||
        bidi_resolve(text, BIDI_CAP + 1U, BIDI_LTR, &result) ||
        bidi_mirror('(') != ')' || bidi_mirror(0x232a) != 0x2329 || bidi_mirror('L') != 'L') {
        return -1;
    }
    return 0;
}
