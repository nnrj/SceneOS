#include "fat_name.h"

#include <scene/memory.h>
#include <scene/utf8.h>

static const struct {
    uint32_t first, last, step;
    int32_t delta;
} folding[] = {
#include <casefold.h>
};

static uint32_t fold(uint32_t cp) {
    if (cp < 128U) {
        return cp >= 'A' && cp <= 'Z' ? cp + 32U : cp;
    }
    size_t low = 0;
    size_t high = sizeof(folding) / sizeof(folding[0]);
    while (low < high) {
        const size_t mid = low + (high - low) / 2U;
        if (cp < folding[mid].first) {
            high = mid;
        } else if (cp > folding[mid].last) {
            low = mid + 1U;
        } else {
            return (cp - folding[mid].first) % folding[mid].step == 0
                ? (uint32_t)((int32_t)cp + folding[mid].delta) : cp;
        }
    }
    return cp;
}

static bool allowed(uint32_t cp) {
    if (cp < 32U || (cp >= 127U && cp < 160U) || cp == 0xffffU ||
        cp == 0xfffeU || cp > 0x10ffffU) {
        return false;
    }
    switch (cp) {
        case '"': case '*': case '/': case ':': case '<':
        case '>': case '?': case '\\': case '|':
            return false;
        default:
            return true;
    }
}

static bool valid_end(const struct fat_string *text) {
    if (!text->length) {
        return false;
    }
    const uint16_t last = text->unit[text->length - 1U];
    return last != '.' && last != ' ';
}

static uint32_t scalar(const struct fat_string *text, size_t *i) {
    const uint32_t high = text->unit[(*i)++];
    if (high < 0xd800U || high > 0xdfffU) {
        return high;
    }
    if (high > 0xdbffU || *i >= text->length) {
        return UINT32_MAX;
    }
    const uint32_t low = text->unit[(*i)++];
    if (low < 0xdc00U || low > 0xdfffU) {
        return UINT32_MAX;
    }
    return 0x10000U + ((high - 0xd800U) << 10U) + (low - 0xdc00U);
}

static uint8_t short_char(uint32_t c) {
    if (c >= 'a' && c <= 'z') {
        return (uint8_t)(c - 'a' + 'A');
    }
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '~') {
        return (uint8_t)c;
    }
    return 0;
}

static bool plain_key(const struct fat_string *text, uint8_t key[11]) {
    memset(key, ' ', 11);
    size_t n = 0;
    bool extension = false;
    for (size_t i = 0; i < text->length; ++i) {
        if (text->unit[i] == '.') {
            if (extension || n == 0) {
                return false;
            }
            extension = true;
            n = 8;
        } else {
            const uint8_t c = short_char(text->unit[i]);
            if (!c || n >= (extension ? 11U : 8U)) {
                return false;
            }
            key[n++] = c;
        }
    }
    return true;
}

int fat_parse_name(struct fat_name *name, const char *input) {
    struct fat_string *text = &name->text;
    text->length = 0;
    struct scene_utf8_stream stream = {0};
    size_t start = 0;
    for (size_t i = 0; input[i]; ++i) {
        uint32_t out[2];
        const size_t n = scene_utf8_feed(&stream, (uint8_t)input[i], out);
        if (!n) {
            continue;
        }
        const uint32_t cp = out[0];
        /* The streaming decoder also emits U+FFFD on an error. Only the
         * literal three-byte encoding of that character is a valid name. */
        if (n != 1U || stream.remaining || !allowed(cp) || (cp == SCENE_UTF8_INVALID &&
            (i - start != 2U || memcmp(input + start, "\xef\xbf\xbd", 3)))) {
            return -SCENE_EINVAL;
        }
        start = i + 1U;
        if (text->length + (cp > 0xffffU ? 2U : 1U) > FAT_NAME_LIMIT) {
            return -SCENE_ENAMETOOLONG;
        }
        if (cp <= 0xffffU) {
            text->unit[text->length++] = (uint16_t)cp;
        } else {
            text->unit[text->length++] = (uint16_t)(0xd800U + ((cp - 0x10000U) >> 10U));
            text->unit[text->length++] = (uint16_t)(0xdc00U + ((cp - 0x10000U) & 1023U));
        }
    }
    if (stream.remaining || !valid_end(text)) {
        return -SCENE_EINVAL;
    }
    name->parts = plain_key(text, name->key) ? 0 :
        (uint8_t)((text->length + FAT_NAME_UNITS - 1U) / FAT_NAME_UNITS);
    return 0;
}

void fat_make_alias(const struct fat_string *text, uint32_t number, uint8_t key[11]) {
    memset(key, ' ', 11);
    size_t suffix = 8;
    do {
        key[--suffix] = (uint8_t)('0' + number % 10U);
        number /= 10U;
    } while (number != 0);
    key[--suffix] = '~';
    size_t dot = text->length;
    for (size_t i = 1; i < text->length; ++i) {
        if (text->unit[i] == '.') {
            dot = i;
        }
    }
    size_t n = 0;
    for (size_t i = 0; i < dot && n < suffix;) {
        const uint32_t cp = scalar(text, &i);
        if (cp != ' ' && cp != '.') {
            const uint8_t c = short_char(cp);
            key[n++] = c ? c : '_';
        }
    }
    if (n == 0) {
        key[n++] = '_';
    }
    memmove(key + n, key + suffix, 8U - suffix);
    memset(key + n + 8U - suffix, ' ', suffix - n);
    n = 8;
    for (size_t i = dot + 1U; i < text->length && n < 11;) {
        const uint32_t cp = scalar(text, &i);
        if (cp != ' ') {
            const uint8_t c = short_char(cp);
            key[n++] = c ? c : '_';
        }
    }
}

/* A matching candidate has ~digits immediately before the optional
 * extension. Verify the whole generated name, including Unicode folds. */
uint32_t fat_alias_number(const struct fat_string *base, const struct fat_string *other) {
    if (other->length > 12U) {
        return 0;
    }
    size_t end = 0;
    while (end < other->length && other->unit[end] != '.') {
        ++end;
    }
    size_t start = end;
    while (start && other->unit[start - 1U] >= '0' && other->unit[start - 1U] <= '9') {
        --start;
    }
    if (start == end || start < 2U || other->unit[start - 1U] != '~' || end - start > 5U) {
        return 0;
    }
    uint32_t number = 0;
    while (start < end) {
        number = number * 10U + (other->unit[start++] - (uint32_t)'0');
    }
    if (!number || number >= FAT_ALIAS_LIMIT) {
        return 0;
    }
    uint8_t key[11];
    struct fat_string candidate;
    fat_make_alias(base, number, key);
    return fat_short_text(key, &candidate) && fat_match(&candidate, other) ? number : 0;
}

bool fat_match(const struct fat_string *text, const struct fat_string *other) {
    size_t i = 0, j = 0;
    while (i < text->length && j < other->length) {
        if (fold(scalar(text, &i)) != fold(scalar(other, &j))) {
            return false;
        }
    }
    return i == text->length && j == other->length;
}

bool fat_short_text(const uint8_t *entry, struct fat_string *text) {
    text->length = 0;
    for (size_t i = 0; i < 11U; ++i) {
        if (entry[i] == ' ') {
            continue;
        }
        if (!short_char(entry[i]) || (i != 0 && i != 8 && entry[i - 1U] == ' ')) {
            return false;
        }
        if (i == 8U) {
            text->unit[text->length++] = '.';
        }
        text->unit[text->length++] = entry[i];
    }
    return entry[0] != ' ';
}

int fat_display(const struct fat_string *text, char *output, size_t capacity) {
    size_t n = 0;
    for (size_t i = 0; i < text->length;) {
        if (n >= capacity) {
            return -SCENE_ENAMETOOLONG;
        }
        const size_t bytes = scene_text_input_encode_utf8(scalar(text, &i),
            (uint8_t *)output + n, capacity - n - 1U);
        if (!bytes) {
            return -SCENE_ENAMETOOLONG;
        }
        n += bytes;
    }
    if (n >= capacity) {
        return -SCENE_ENAMETOOLONG;
    }
    output[n] = 0;
    return 0;
}

static uint8_t checksum(const uint8_t *key) {
    uint8_t sum = 0;
    for (size_t i = 0; i < 11; ++i) {
        const unsigned rotated = ((unsigned)sum >> 1U) | ((unsigned)(sum & 1U) << 7U);
        sum = (uint8_t)(rotated + key[i]);
    }
    return sum;
}

static const uint8_t offsets[FAT_NAME_UNITS] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};

void fat_put_part(const struct fat_name *name, uint8_t index, uint8_t entry[32]) {
    memset(entry, 0, 32);
    entry[0] = (uint8_t)(index | (index == name->parts ? 0x40U : 0U));
    entry[11] = FAT_NAME_ATTR;
    entry[13] = checksum(name->key);
    for (size_t i = 0; i < FAT_NAME_UNITS; ++i) {
        const size_t n = (index - 1U) * FAT_NAME_UNITS + i;
        const uint16_t unit = n < name->text.length ? name->text.unit[n] :
            n == name->text.length ? 0 : 0xffffU;
        entry[offsets[i]] = (uint8_t)unit;
        entry[offsets[i] + 1U] = (uint8_t)(unit >> 8U);
    }
}

bool fat_get_part(struct fat_parts *parts, const uint8_t *entry) {
    if (entry[11] != FAT_NAME_ATTR || entry[12] || entry[26] || entry[27]) {
        return false;
    }
    if (!parts->count) {
        const uint8_t count = (uint8_t)(entry[0] & ~0x40U);
        if (!(entry[0] & 0x40U) || count == 0 || count > FAT_NAME_PARTS) {
            return false;
        }
        parts->count = parts->next = count;
        parts->check = entry[13];
    } else if (parts->next == 0 || entry[0] != parts->next || entry[13] != parts->check) {
        return false;
    }
    --parts->next;
    for (size_t i = 0; i < FAT_NAME_UNITS; ++i) {
        const uint8_t *p = entry + offsets[i];
        parts->text.unit[parts->next * FAT_NAME_UNITS + i] =
            (uint16_t)(p[0] | (uint32_t)p[1] << 8U);
    }
    return true;
}

bool fat_finish_parts(struct fat_parts *parts, const uint8_t *entry) {
    if (!parts->count || parts->next != 0 || checksum(entry) != parts->check) {
        return false;
    }
    struct fat_string *text = &parts->text;
    const uint16_t size = (uint16_t)(parts->count * FAT_NAME_UNITS);
    text->length = 0;
    while (text->length < size && text->unit[text->length] != 0) {
        ++text->length;
    }
    if (text->length > FAT_NAME_LIMIT || text->length + FAT_NAME_UNITS <= size ||
        !valid_end(text)) {
        return false;
    }
    for (size_t i = text->length + 1U; i < size; ++i) {
        if (text->unit[i] != 0xffffU) {
            return false;
        }
    }
    for (size_t i = 0; i < text->length;) {
        if (!allowed(scalar(text, &i))) {
            return false;
        }
    }
    return true;
}
