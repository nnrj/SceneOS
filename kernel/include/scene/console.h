#ifndef SCENE_CONSOLE_H
#define SCENE_CONSOLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool scene_console_start(void);
/* Called on the inherited console input endpoint in sleepable context. */
int64_t scene_console_read(uintptr_t address, size_t size);

#endif
