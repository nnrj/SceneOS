#ifndef SCENE_BIDI_H
#define SCENE_BIDI_H

#include <stddef.h>
#include <stdint.h>

#define BIDI_CAP 192U
#define BIDI_REMOVED 255U

enum paragraph_direction { BIDI_LTR, BIDI_RTL, BIDI_AUTO };

/* One paragraph on a single line. order maps visible positions to original
 * indices, level is indexed by logical position, including X9 removals. */
struct bidi_line {
    uint8_t base, count;
    uint8_t level[BIDI_CAP], order[BIDI_CAP];
};

int bidi_resolve(const uint32_t *text, size_t n, enum paragraph_direction hint,
    struct bidi_line *out);
uint32_t bidi_mirror(uint32_t c);
int bidi_control(uint32_t c);
uint32_t bidi_anchor(uint32_t c);

#if defined(SCENEOS_PROGRAM_SELF_TEST)
int bidi_verify(const uint8_t *bytes, size_t size);
int bidi_conformance(void);
#endif

#endif
