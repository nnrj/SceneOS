#ifndef SCENE_PS2_KEYBOARD_PROTOCOL_H
#define SCENE_PS2_KEYBOARD_PROTOCOL_H

#include <scene/input.h>

#define LED_SCROLL 1U
#define LED_NUM 2U
#define LED_CAPS 4U

struct scene_ps2_key_decoder {
    bool down[SCENE_KEY_COUNT];
    uint8_t locks;
    bool extended;
    size_t pause;
};

enum scene_ps2_led_phase {
    LED_IDLE, LED_SEND_COMMAND, LED_WAIT_COMMAND, LED_SEND_MASK, LED_WAIT_MASK, LED_FAILED
};

struct scene_ps2_led_state {
    enum scene_ps2_led_phase phase;
    uint8_t acknowledged;
    uint8_t in_flight;
    uint8_t attempts;
    uint64_t started;
};

/* Set 1 with controller translation. Pause has no break sequence. */
size_t scene_ps2_decode_key(struct scene_ps2_key_decoder *decoder, uint8_t byte,
    struct scene_key_event events[2]);
void scene_ps2_led_step(struct scene_ps2_led_state *state, uint8_t desired, uint64_t tick,
    bool (*write)(uint8_t value));
bool scene_ps2_led_reply(struct scene_ps2_led_state *state, uint8_t byte, uint64_t tick);

#endif
