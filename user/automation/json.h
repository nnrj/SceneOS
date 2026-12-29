#ifndef SCENE_AUTOMATION_JSON_H
#define SCENE_AUTOMATION_JSON_H

#include <scene.h>
#include <stdbool.h>

/* The wire subset has objects, booleans, unsigned integers and strings.
 * Index zero is the root. Reject duplicate decoded keys before lookup. */
struct json_field {
    unsigned parent;
    const char *name;
    enum { JSON_OBJECT, JSON_STRING, JSON_BOOL, JSON_UINT } type;
    const char *text;
    uint64_t number;
    bool used;
};

struct json_doc {
    struct json_field fields[32];
    unsigned count;
    char strings[SCENE_REQUEST_MAX + 1];
};

bool json_parse(struct json_doc *doc, const uint8_t *bytes, size_t size);
struct json_field *json_take(struct json_doc *doc, unsigned parent, const char *name);
const char *json_string(struct json_doc *doc, unsigned parent, const char *name);
bool json_consumed(const struct json_doc *doc);

struct json_output {
    char text[SCENE_REQUEST_MAX + 1];
    size_t length;
    bool failed;
};

void json_raw(struct json_output *out, const char *literal);
void json_quote(struct json_output *out, const char *value);
void json_number(struct json_output *out, uint64_t value);

#endif
