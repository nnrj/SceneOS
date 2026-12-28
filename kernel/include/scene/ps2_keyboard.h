#ifndef SCENE_PS2_KEYBOARD_H
#define SCENE_PS2_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

bool scene_ps2_keyboard_init(void);
void scene_ps2_keyboard_service(void);
/* True when the keyboard acknowledged the current Scroll/Num/Caps mask. */
bool scene_ps2_keyboard_leds(uint8_t *mask);
uint64_t scene_ps2_keyboard_scancodes(void);

#endif
