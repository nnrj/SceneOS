#ifndef SCENE_CORE_CLOCK_INTERNAL_H
#define SCENE_CORE_CLOCK_INTERNAL_H

#include <stdbool.h>

/* BSP, after CPU discovery and before scheduling parallel work. */
bool scene_clock_join_cpus(void);

#endif
