#include <scene/text_input.h>

bool scene_text_input_translate(
    enum scene_keyboard_layout layout,
    const struct scene_input_event *input,
    struct scene_text_event *text
) {
    if (input == 0 || text == 0 || input->type != SCENE_INPUT_EVENT_KEY || !input->key.pressed) {
        return false;
    }
    const uint32_t scalar = scene_key_symbol(layout, input->key.code, input->key.modifiers);
    if (scalar == 0) {
        return false;
    }
    *text = (struct scene_text_event){
        .source_sequence = input->sequence, .codepoint = scalar, .repeat = input->key.repeat
    };
    return true;
}
