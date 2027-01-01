#include "key_state.h"

uint8_t key_modifiers(const struct key_state *state) {
    const bool *down = state->down;
    uint8_t value = 0;
    if (down[SCENE_KEY_LEFT_SHIFT] || down[SCENE_KEY_RIGHT_SHIFT]) {
        value |= SCENE_KEY_MODIFIER_SHIFT;
    }
    if (down[SCENE_KEY_LEFT_CONTROL] || down[SCENE_KEY_RIGHT_CONTROL]) {
        value |= SCENE_KEY_MODIFIER_CONTROL;
    }
    if (down[SCENE_KEY_LEFT_ALT] || down[SCENE_KEY_RIGHT_ALT]) {
        value |= SCENE_KEY_MODIFIER_ALT;
    }
    if (down[SCENE_KEY_RIGHT_ALT] && !down[SCENE_KEY_LEFT_ALT]) {
        value |= SCENE_KEY_MODIFIER_ALTGR;
    }
    if (down[SCENE_KEY_LEFT_SUPER] || down[SCENE_KEY_RIGHT_SUPER]) {
        value |= SCENE_KEY_MODIFIER_SUPER;
    }
    if (state->locks & LED_CAPS) {
        value |= SCENE_KEY_MODIFIER_CAPS_LOCK;
    }
    if (state->locks & LED_NUM) {
        value |= SCENE_KEY_MODIFIER_NUM_LOCK;
    }
    if (state->locks & LED_SCROLL) {
        value |= SCENE_KEY_MODIFIER_SCROLL_LOCK;
    }
    return value;
}

struct scene_key_event key_transition(struct key_state *state, enum scene_key_code code, bool pressed) {
    const bool repeat = pressed && state->down[code];
    state->down[code] = pressed;
    if (pressed && !repeat) {
        if (code == SCENE_KEY_CAPS_LOCK) {
            state->locks ^= LED_CAPS;
        } else if (code == SCENE_KEY_NUM_LOCK) {
            state->locks ^= LED_NUM;
        } else if (code == SCENE_KEY_SCROLL_LOCK) {
            state->locks ^= LED_SCROLL;
        }
    }
    return (struct scene_key_event){
        .code = code, .modifiers = key_modifiers(state), .pressed = pressed, .repeat = repeat
    };
}
