#ifndef SCENE_MEMORY_GUARD_H
#define SCENE_MEMORY_GUARD_H

#include <stdbool.h>

/* Enter only from boot, normal kernel work or serialized scheduler paths.
 * Never allocate or change mappings from an IRQ, NMI or exception handler. */
bool scene_memory_guard_enter(void);
void scene_memory_guard_leave(bool acquired);

#endif
