#ifndef SCENE_TEXT_INPUT_H
#define SCENE_TEXT_INPUT_H

#include <scene/input.h>
#include <scene/keymap.h>
#include <scene/utf8.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct scene_text_event {
    uint64_t source_sequence;
    uint32_t codepoint;
    bool repeat;
};

/* Consumer-side translation; no queue access or persistent modifier state.
 * False means no text; the caller's output remains unchanged. */
bool scene_text_input_translate(
    enum scene_keyboard_layout layout,
    const struct scene_input_event *input,
    struct scene_text_event *text
);

#endif
