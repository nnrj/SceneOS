#ifndef SCENE_UNICODE_H
#define SCENE_UNICODE_H

#include <stddef.h>
#include <stdint.h>

/* Zero-initialize at start of text. Each step reports a boundary BEFORE
 * the supplied scalar. Keep state across pipe reads and IPC fragments. */
struct grapheme {
    uint8_t previous, indic, pictograph, odd_flag, started;
};

int grapheme_step(struct grapheme *state, uint32_t scalar);
size_t grapheme_next(const uint32_t *text, size_t length);
size_t grapheme_previous(const uint32_t *text, size_t end);
size_t grapheme_ceil(const uint32_t *text, size_t length, size_t pos);
int nonspacing_mark(uint32_t scalar);

/* Use separate output storage with room for canonical decomposition.
 * Errors return SIZE_MAX. The source is never modified. */
size_t unicode_nfc(const uint32_t *text, size_t length, uint32_t *out, size_t capacity);

#if defined(SCENEOS_PROGRAM_SELF_TEST)
int unicode_conformance(void);
#endif

#endif
