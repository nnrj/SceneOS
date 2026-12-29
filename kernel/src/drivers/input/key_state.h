#ifndef SCENE_KEY_STATE_H
#define SCENE_KEY_STATE_H

#include <scene/input.h>

#define LED_SCROLL 1U
#define LED_NUM 2U
#define LED_CAPS 4U

struct key_state {
    bool down[SCENE_KEY_COUNT];
    uint8_t locks;
};

uint8_t key_modifiers(const struct key_state *state);
struct scene_key_event key_transition(struct key_state *state, enum scene_key_code code, bool pressed);

#endif
