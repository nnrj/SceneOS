#ifndef SCENE_UNITS_H
#define SCENE_UNITS_H

#include <arithmetic.h>

#if UNIT_VERSION == 1
int scale_units(const char *value, const char *from, const char *to, char out[RESULT_CAP]);
#else
struct conversion {
    const char *value, *from, *to;
    char result[RESULT_CAP];
};

int convert_units(struct conversion *request);
#endif

#endif
