#ifndef SCENE_KEYMAP_H
#define SCENE_KEYMAP_H

#include <scene/keys.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum scene_keyboard_layout {
    SCENE_KEYBOARD_LAYOUT_US = 1,
    SCENE_KEYBOARD_LAYOUT_INTL,
    SCENE_KEYBOARD_LAYOUT_DE,
    SCENE_KEYBOARD_LAYOUT_AR
};

struct scene_composition {
    enum scene_keyboard_layout layout;
    uint32_t accent;
};

/* Resolve keypad navigation without changing the physical key event. */
uint32_t scene_key_action(uint32_t key, uint32_t modifiers);
/* Resolve the first printable symbol. Zero denotes no text.
 * Use scene_compose_key for multi-scalar Arabic keys and dead keys. */
uint32_t scene_key_symbol(enum scene_keyboard_layout layout, uint32_t key, uint32_t modifiers);
/* Pass key presses only. Returns up to two Unicode scalars. Escape and
 * backspace cancel an accent. Switching focus/layout must reset accent. */
size_t scene_compose_key(struct scene_composition *state, uint32_t key,
    uint32_t modifiers, bool repeat, uint32_t output[2]);
/* Returns the ASCII base and spacing accent for a supported accented letter. */
bool scene_latin_parts(uint32_t scalar, uint32_t *base, uint32_t *accent);

#endif
