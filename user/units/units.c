#include "units.h"
#include <string.h>

struct unit {
    const char *name;
    const char *canonical;
    const char *inverse;
    unsigned dimension;
};

/* Convert through metres, kilograms or degrees Celsius. Leave rounding
 * until the arithmetic library has evaluated the entire expression. */
static const struct unit units[] = {
    {"m", "", "", 1}, {"km", "*1000", "/1000", 1},
    {"mi", "*1609.344", "/1609.344", 1}, {"ft", "*0.3048", "/0.3048", 1},
    {"kg", "", "", 2}, {"lb", "*0.45359237", "/0.45359237", 2},
#if UNIT_VERSION == 2
    {"c", "", "", 3}, {"f", "-32)*5/9", "*9/5+32", 3},
    {"k", "-273.15", "+273.15", 3},
#endif
};

static const struct unit *find(const char *key) {
    for (size_t i = 0; i < sizeof(units) / sizeof(*units); ++i) {
        if (!strcmp(key, units[i].name)) {
            return &units[i];
        }
    }
    return 0;
}

static int evaluate(const char *value, const char *from, const char *to, char out[RESULT_CAP]) {
    const struct unit *a = find(from), *b = find(to);
    if (!a || !b || a->dimension != b->dimension || !*value || strlen(value) > 24) {
        return 0;
    }
    for (size_t i = 0; value[i]; ++i) {
        if ((value[i] < '0' || value[i] > '9') && value[i] != '.' &&
            (i || (value[i] != '-' && value[i] != '+'))) {
            return 0;
        }
    }
    char input[96];
    size_t used = 0;
    const char *parts[] = {"(", !strcmp(from, "f") ? "(" : "", value, a->canonical,
        ")", b->inverse};
    for (size_t i = 0; i < sizeof(parts) / sizeof(*parts); ++i) {
        const size_t n = strlen(parts[i]);
        if (used + n >= sizeof(input)) {
            return 0;
        }
        memcpy(input + used, parts[i], n);
        used += n;
    }
    input[used] = 0;
    return calculate(input, out);
}

#if UNIT_VERSION == 1
int scale_units(const char *value, const char *from, const char *to, char out[RESULT_CAP]) {
    return evaluate(value, from, to, out);
}
#else
int convert_units(struct conversion *request) {
    return evaluate(request->value, request->from, request->to, request->result);
}
#endif
