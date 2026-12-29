#ifndef SCENE_PREFERENCES_H
#define SCENE_PREFERENCES_H

#include <window.h>
#include <scene/keymap.h>

struct preferences {
    uint32_t theme;
    uint32_t scale;
    uint32_t layout;
    uint32_t pinyin;
    uint32_t speed;
};

#define DEFAULT_PREFERENCES ((struct preferences){0, 100, SCENE_KEYBOARD_LAYOUT_US, 0, 100})
#define SETTINGS_WIDTH 580U
#define SETTINGS_HEIGHT 368U

_Static_assert(sizeof(struct preferences) == 20U, "Settings wire format changed");

extern struct preferences settings;

#endif
