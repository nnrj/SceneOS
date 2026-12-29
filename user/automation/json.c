#include "json.h"
#include <scene/utf8.h>
#include <string.h>

struct parser {
    const uint8_t *p, *end;
    struct json_doc *doc;
    char *next;
};

static void space(struct parser *s) {
    while (s->p < s->end && (*s->p == ' ' || *s->p == '\t' || *s->p == '\r' || *s->p == '\n')) {
        ++s->p;
    }
}

static bool match(struct parser *s, const char *word) {
    const size_t n = strlen(word);
    if ((size_t)(s->end - s->p) < n || memcmp(s->p, word, n)) {
        return false;
    }
    s->p += n;
    return true;
}

static bool hex4(struct parser *s, uint32_t *value) {
    *value = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (s->p == s->end) {
            return false;
        }
        const uint32_t c = *s->p++;
        *value <<= 4;
        if (c >= '0' && c <= '9') {
            *value += c - '0';
        } else if ((c | 32U) >= 'a' && (c | 32U) <= 'f') {
            *value += (c | 32U) - 'a' + 10U;
        } else {
            return false;
        }
    }
    return true;
}

static bool escape(struct parser *s) {
    if (s->p == s->end) {
        return false;
    }
    const uint8_t c = *s->p++;
    const char names[] = "\"\\/bfnrt";
    for (size_t i = 0; i < sizeof(names) - 1; ++i) {
        if (c == (uint8_t)names[i]) {
            *s->next++ = "\"\\/\b\f\n\r\t"[i];
            return true;
        }
    }
    uint32_t scalar;
    if (c != 'u' || !hex4(s, &scalar) || !scalar) {
        return false;
    }
    if (scalar >= 0xd800 && scalar <= 0xdbff) {
        uint32_t low;
        if (!match(s, "\\u") || !hex4(s, &low) || low < 0xdc00 || low > 0xdfff) {
            return false;
        }
        scalar = 0x10000U + ((scalar - 0xd800U) << 10) + low - 0xdc00U;
    }
    const size_t n = scene_text_input_encode_utf8(scalar, (uint8_t *)s->next, 4);
    s->next += n;
    return n != 0;
}

/* Every decoded string including its terminator is shorter than the original
 * quoted token. The entire arena therefore fits in the input byte budget. */
static const char *string_value(struct parser *s) {
    if (!match(s, "\"")) {
        return 0;
    }
    const char *start = s->next;
    while (s->p < s->end) {
        if (match(s, "\"")) {
            *s->next++ = 0;
            return start;
        }
        if (match(s, "\\")) {
            if (!escape(s)) {
                return 0;
            }
        } else if (*s->p < 0x20) {
            return 0;
        } else if (*s->p < 0x80) {
            *s->next++ = (char)*s->p++;
        } else {
            struct scene_utf8_stream stream = {0};
            uint32_t scalars[2];
            const uint8_t *first = s->p;
            do {
                if (s->p == s->end) {
                    return 0;
                }
            } while (!scene_utf8_feed(&stream, *s->p++, scalars));
            uint8_t encoded[4];
            const size_t n = scene_text_input_encode_utf8(scalars[0], encoded, sizeof(encoded));
            if (n != (size_t)(s->p - first) || memcmp(first, encoded, n)) {
                return 0;
            }
            memcpy(s->next, encoded, n);
            s->next += n;
        }
    }
    return 0;
}

static bool unsigned_value(struct parser *s, struct json_field *field) {
    field->type = JSON_UINT;
    if (match(s, "0")) {
        return true;
    }
    const uint8_t *first = s->p;
    while (s->p < s->end && *s->p >= '0' && *s->p <= '9') {
        const unsigned digit = *s->p++ - (unsigned)'0';
        if (field->number > (UINT64_MAX - digit) / 10U) {
            return false;
        }
        field->number = field->number * 10U + digit;
    }
    return first != s->p;
}

static bool object(struct parser *s, unsigned parent, unsigned depth) {
    struct json_doc *doc = s->doc;
    if (depth > 3 || !match(s, "{")) {
        return false;
    }
    space(s);
    if (match(s, "}")) {
        return true;
    }
    do {
        space(s);
        const char *name = string_value(s);
        space(s);
        if (!name || !match(s, ":") || doc->count == sizeof(doc->fields) / sizeof(doc->fields[0])) {
            return false;
        }
        for (unsigned i = 1; i < doc->count; ++i) {
            if (doc->fields[i].parent == parent && !strcmp(doc->fields[i].name, name)) {
                return false;
            }
        }
        const unsigned index = doc->count++;
        struct json_field *f = &doc->fields[index];
        *f = (struct json_field){.name = name, .parent = parent};
        space(s);
        if (s->p == s->end) {
            return false;
        }
        if (*s->p == '{') {
            if (!object(s, index, depth + 1)) {
                return false;
            }
        } else if (*s->p == '"') {
            f->type = JSON_STRING;
            f->text = string_value(s);
            if (!f->text) {
                return false;
            }
        } else if (match(s, "true")) {
            f->type = JSON_BOOL;
            f->number = 1;
        } else if (match(s, "false")) {
            f->type = JSON_BOOL;
        } else if (!unsigned_value(s, f)) {
            return false;
        }
        space(s);
    } while (match(s, ","));
    return match(s, "}");
}

bool json_parse(struct json_doc *doc, const uint8_t *bytes, size_t size) {
    if (!size || size > SCENE_REQUEST_MAX) {
        return false;
    }
    struct parser s = {bytes, bytes + size, doc, doc->strings};
    doc->count = 1;
    space(&s);
    if (!object(&s, 0, 1)) {
        return false;
    }
    space(&s);
    return s.p == s.end;
}

struct json_field *json_take(struct json_doc *doc, unsigned parent, const char *name) {
    for (unsigned i = 1; i < doc->count; ++i) {
        struct json_field *f = &doc->fields[i];
        if (f->parent == parent && !strcmp(f->name, name)) {
            f->used = true;
            return f;
        }
    }
    return 0;
}

const char *json_string(struct json_doc *doc, unsigned parent, const char *name) {
    const struct json_field *f = json_take(doc, parent, name);
    return f && f->type == JSON_STRING ? f->text : 0;
}

bool json_consumed(const struct json_doc *doc) {
    for (unsigned i = 1; i < doc->count; ++i) {
        if (!doc->fields[i].used) {
            return false;
        }
    }
    return true;
}

static void append(struct json_output *out, char c) {
    if (out->length == SCENE_REQUEST_MAX) {
        out->failed = true;
    } else {
        out->text[out->length++] = c;
        out->text[out->length] = 0;
    }
}

void json_raw(struct json_output *out, const char *literal) {
    while (*literal) {
        append(out, *literal++);
    }
}

void json_quote(struct json_output *out, const char *value) {
    append(out, '"');
    while (*value) {
        const unsigned char c = (unsigned char)*value++;
        if (c < 0x20) {
            const char digits[] = "0123456789abcdef";
            json_raw(out, "\\u00");
            append(out, digits[c >> 4]);
            append(out, digits[c & 15U]);
        } else {
            if (c == '"' || c == '\\') {
                append(out, '\\');
            }
            append(out, (char)c);
        }
    }
    append(out, '"');
}

void json_number(struct json_output *out, uint64_t value) {
    char digits[20];
    size_t n = 0;
    do {
        digits[n++] = (char)('0' + value % 10U);
        value /= 10U;
    } while (value);
    while (n) {
        append(out, digits[--n]);
    }
}
