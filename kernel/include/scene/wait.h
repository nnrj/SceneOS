#ifndef SCENE_WAIT_H
#define SCENE_WAIT_H

#include <stdint.h>

/* All other deadlines are absolute scene_clock_monotonic_ns() values. */
#define SCENE_WAIT_FOREVER UINT64_MAX

enum scene_wait_result {
    SCENE_WAIT_INVALID = 0,
    SCENE_WAIT_SATISFIED,
    SCENE_WAIT_TIMED_OUT,
    SCENE_WAIT_CANCELLED
};

#endif
