#ifndef SCENE_COPY_H
#define SCENE_COPY_H

#include <stdint.h>

/* Require the caller's mount revision and exclude writers while copying. */
int copy_file(const char *source, const char *target, int64_t revision,
    int (*progress)(uint64_t bytes));

#endif
