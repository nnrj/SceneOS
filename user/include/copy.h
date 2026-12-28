#ifndef SCENE_COPY_H
#define SCENE_COPY_H

#include <stdint.h>

/* Exclusive publication. A negative revision requests ordinary cp semantics. */
int copy_file(const char *source, const char *target, int64_t revision,
    int (*progress)(uint64_t bytes));

#endif
