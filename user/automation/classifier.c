#include "intent.h"
#include <stdbool.h>
#include <string.h>

struct feature {
    const char *text;
    uint8_t weight, policy;
};

struct example {
    uint16_t first, count, mass, label;
};

#include "intent_index.h"

struct terms {
    char token[MAX_FEATURES][INTENT_TEXT + 1];
    uint16_t ids[MAX_FEATURES];
    unsigned count, mass;
};

/* One inference at a time. Leave room on the 64 KiB stack for IPC. */
static struct terms query;

static unsigned lookup(const char *text) {
    unsigned lo = 1, hi = sizeof(vocabulary) / sizeof(vocabulary[0]);
    while (lo < hi) {
        const unsigned i = lo + (hi - lo) / 2U;
        const int order = strcmp(text, vocabulary[i].text);
        if (!order) {
            return i;
        }
        if (order > 0) {
            lo = i + 1U;
        } else {
            hi = i;
        }
    }
    return 0;
}

static bool add(const char *word) {
    const unsigned id = lookup(word);
    if (vocabulary[id].policy) {
        return vocabulary[id].policy == 2;
    }
    for (unsigned i = 0; i < query.count; ++i) {
        if (query.ids[i] == id && (id || !strcmp(word, query.token[i]))) {
            return true;
        }
    }
    if (query.count == MAX_FEATURES) {
        return false;
    }
    if (!id) {
        memcpy(query.token[query.count], word, strlen(word) + 1);
    }
    query.ids[query.count++] = (uint16_t)id;
    query.mass += id ? vocabulary[id].weight : UNKNOWN_WEIGHT;
    return true;
}

static bool letter(uint8_t c) {
    return (c | 32U) >= 'a' && (c | 32U) <= 'z';
}

static bool extract(const char *text) {
    const uint8_t *p = (const uint8_t *)text;
    const uint8_t *end = p + strlen(text);
    char pair[7] = {0};
    query.count = query.mass = 0;
    while (p < end) {
        if (letter(*p)) {
            char word[INTENT_TEXT + 1];
            size_t n = 0;
            while (p < end && letter(*p)) {
                word[n++] = (char)(*p++ | 32U);
            }
            word[n] = 0;
            if (!add(word)) {
                return false;
            }
            pair[0] = 0;
        } else if (*p == ' ' || *p == '\t' || *p == ',' || *p == '.' || *p == '?' || *p == '!') {
            ++p;
            pair[0] = 0;
        } else {
            if (end - p < 3 || (p[0] & 0xf0U) != 0xe0U ||
                (p[1] & 0xc0U) != 0x80U || (p[2] & 0xc0U) != 0x80U) {
                return false;
            }
            const uint32_t c = ((p[0] & 15U) << 12) | ((p[1] & 63U) << 6) | (p[2] & 63U);
            if (c >= 0x4e00 && c <= 0x9fff) {
                memcpy(pair + 3, p, 3);
                if (!add(pair + 3) || (pair[0] && !add(pair))) {
                    return false;
                }
                memcpy(pair, p, 3);
            } else if (c == 0xff0c || c == 0x3002 || c == 0xff1f || c == 0xff01) {
                pair[0] = 0;
            } else {
                return false;
            }
            p += 3;
        }
    }
    return query.mass > 0;
}

struct prediction classify(const char *text) {
    struct prediction result = {0};
    if (strlen(text) > INTENT_TEXT || !extract(text)) {
        return result;
    }
    uint32_t scores[INTENT_COUNT] = {0};
    for (unsigned i = 0; i < sizeof(examples) / sizeof(examples[0]); ++i) {
        const struct example *e = &examples[i];
        unsigned shared = 0;
        for (unsigned j = 0; j < e->count; ++j) {
            const unsigned id = indices[e->first + j];
            for (unsigned k = 0; k < query.count; ++k) {
                if (query.ids[k] == id) {
                    shared += vocabulary[id].weight;
                    break;
                }
            }
        }
        /* Weighted Dice similarity in thousandths. Margin is measured
         * against the best other class, not a paraphrase of this one. */
        const unsigned score = 2000U * shared / (query.mass + e->mass);
        if (score > scores[e->label]) {
            scores[e->label] = score;
        }
    }
    unsigned second = 0;
    for (unsigned i = 1; i < INTENT_COUNT; ++i) {
        if (scores[i] > result.score) {
            second = result.score;
            result.score = scores[i];
            result.label = i;
        } else if (scores[i] > second) {
            second = scores[i];
        }
    }
    result.margin = result.score - second;
    if (result.score < MIN_SCORE || result.margin < MIN_MARGIN) {
        result.label = INTENT_REJECT;
    }
    return result;
}
