#ifndef SCENE_USB_HID_H
#define SCENE_USB_HID_H

#include "key_state.h"

/* USB HID 1.11. One unnumbered report per interrupt IN endpoint. */
struct hid_field {
    uint16_t bit;
    uint8_t width;
    int32_t min, max;
    bool relative;
};

struct hid_pointer {
    struct hid_field x, y, wheel, buttons[5];
    size_t bytes;
    uint8_t previous;
};

struct hid_keyboard {
    struct key_state state;
    enum scene_key_code repeating;
    uint64_t next;
};

bool hid_pointer_parse(struct hid_pointer *out, const uint8_t *data, size_t length);
bool hid_pointer_decode(struct hid_pointer *p, const uint8_t *data, size_t length,
    struct scene_pointer_event *out);
bool hid_keyboard_decode(struct hid_keyboard *k, const uint8_t *data, size_t length, uint64_t now);
void hid_keyboard_tick(struct hid_keyboard *k, uint64_t now);
uint8_t hid_leds(const struct hid_keyboard *k);

#endif
