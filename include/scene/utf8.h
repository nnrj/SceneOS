#ifndef SCENE_UTF8_H
#define SCENE_UTF8_H

#include <stddef.h>
#include <stdint.h>

#define SCENE_UTF8_INVALID UINT32_C(0xfffd)

size_t scene_text_input_encode_utf8(uint32_t scalar, uint8_t *bytes, size_t capacity);

/* Zero-initialize a stream. One byte can finish a malformed prefix and
 * also emit a fresh ASCII scalar. Finish emits one replacement on truncation. */
struct scene_utf8_stream {
    uint32_t value;
    uint8_t remaining;
    uint8_t low;
    uint8_t high;
};

size_t scene_utf8_feed(struct scene_utf8_stream *stream, uint8_t byte, uint32_t out[2]);
size_t scene_utf8_finish(struct scene_utf8_stream *stream, uint32_t out[2]);

#endif
