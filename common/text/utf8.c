#include <scene/utf8.h>

size_t scene_text_input_encode_utf8(
    uint32_t codepoint, uint8_t *buffer, size_t capacity
) {
    if (buffer == 0 || codepoint > UINT32_C(0x10ffff) ||
        (codepoint >= UINT32_C(0xd800) && codepoint <= UINT32_C(0xdfff))) {
        return 0;
    }
    uint8_t encoded[4];
    size_t length;
    if (codepoint <= UINT32_C(0x7f)) {
        length = 1U;
        encoded[0] = (uint8_t)codepoint;
    } else if (codepoint <= UINT32_C(0x7ff)) {
        length = 2U;
        encoded[0] = (uint8_t)(0xc0U | (codepoint >> 6U));
        encoded[1] = (uint8_t)(0x80U | (codepoint & 0x3fU));
    } else if (codepoint <= UINT32_C(0xffff)) {
        length = 3U;
        encoded[0] = (uint8_t)(0xe0U | (codepoint >> 12U));
        encoded[1] = (uint8_t)(0x80U | ((codepoint >> 6U) & 0x3fU));
        encoded[2] = (uint8_t)(0x80U | (codepoint & 0x3fU));
    } else {
        length = 4U;
        encoded[0] = (uint8_t)(0xf0U | (codepoint >> 18U));
        encoded[1] = (uint8_t)(0x80U | ((codepoint >> 12U) & 0x3fU));
        encoded[2] = (uint8_t)(0x80U | ((codepoint >> 6U) & 0x3fU));
        encoded[3] = (uint8_t)(0x80U | (codepoint & 0x3fU));
    }
    if (capacity < length) {
        return 0;
    }
    for (size_t index = 0; index < length; ++index) {
        buffer[index] = encoded[index];
    }
    return length;
}

size_t scene_utf8_feed(struct scene_utf8_stream *stream, uint8_t byte, uint32_t out[2]) {
    size_t produced = 0;
    if (stream->remaining != 0) {
        if (byte >= stream->low && byte <= stream->high) {
            stream->value = (stream->value << 6U) | (byte & 63U);
            stream->low = 0x80U;
            stream->high = 0xbfU;
            if (--stream->remaining == 0) {
                out[produced++] = stream->value;
            }
            return produced;
        }
        stream->remaining = 0;
        out[produced++] = SCENE_UTF8_INVALID;
    }
    if (byte < 0x80U) {
        out[produced++] = byte;
    } else if (byte < 0xc2U || byte > 0xf4U) {
        out[produced++] = SCENE_UTF8_INVALID;
    } else {
        stream->remaining = byte < 0xe0U ? 1U : byte < 0xf0U ? 2U : 3U;
        stream->value = byte & (0x3fU >> stream->remaining);
        stream->low = byte == 0xe0U ? 0xa0U : byte == 0xf0U ? 0x90U : 0x80U;
        stream->high = byte == 0xedU ? 0x9fU : byte == 0xf4U ? 0x8fU : 0xbfU;
    }
    return produced;
}

size_t scene_utf8_finish(struct scene_utf8_stream *stream, uint32_t out[2]) {
    if (stream->remaining == 0) {
        return 0;
    }
    stream->remaining = 0;
    out[0] = SCENE_UTF8_INVALID;
    return 1;
}
