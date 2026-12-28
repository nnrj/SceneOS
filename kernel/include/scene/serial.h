#ifndef SCENE_SERIAL_H
#define SCENE_SERIAL_H

#include <stdbool.h>

bool scene_serial_init(void);
/* BSP IRQ context. A negative value reports lost or corrupt input. */
typedef void (*scene_serial_listener)(int value);
bool scene_serial_receive(scene_serial_listener listener);
void scene_serial_write_char(char value);
void scene_serial_write(const char *text);

#endif

