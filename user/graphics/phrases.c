#include "phrases.h"
#include <cells.h>
#include <scene.h>
#include <scene/utf8.h>
#include <string.h>

#define MAX_WORDS 50000U
#define MAX_LETTERS 20U

/* See tools/text_assets.py. Each group is in descending frequency order. */
struct phrase {
    char spelling[MAX_LETTERS + 1U];
    uint8_t cuts[3];
    uint16_t han[4];
};

_Static_assert(sizeof(struct phrase) == 32, "PW01 record");
static struct phrase entries[MAX_WORDS];
static size_t size;

static bool valid(const struct phrase *w) {
    if (w->spelling[MAX_LETTERS]) {
        return false;
    }
    size_t n = 0;
    while (n < 4 && w->han[n]) {
        if (w->han[n] < 0x4e00 || w->han[n] > 0x9fff || cell_width(w->han[n]) != 2) {
            return false;
        }
        ++n;
    }
    if (n < 2) {
        return false;
    }
    for (size_t i = n; i < 4; ++i) {
        if (w->han[i] || w->cuts[i - 1U]) {
            return false;
        }
    }
    const size_t length = strlen(w->spelling);
    size_t start = 0;
    for (size_t i = 0; i < n; ++i) {
        const size_t end = i + 1 == n ? length : w->cuts[i];
        if (end <= start || end > length || end - start > 7) {
            return false;
        }
        start = end;
    }
    for (size_t i = 0; i < length; ++i) {
        if (w->spelling[i] < 'a' || w->spelling[i] > 'z') {
            return false;
        }
    }
    return true;
}

bool phrases_init(void) {
    struct {
        char magic[4];
        uint32_t count;
    } header;
    const int fd = open("/share/words.bin", SCENE_O_RDONLY);
    if (fd < 0) {
        return false;
    }
    uint8_t extra;
    const int ok = read_exact(fd, &header, sizeof(header)) && !memcmp(header.magic, "PW01", 4) &&
        header.count && header.count <= MAX_WORDS &&
        read_exact(fd, entries, sizeof(*entries) * header.count) && read(fd, &extra, 1) == 0;
    if (close(fd) || !ok) {
        return false;
    }
    for (size_t i = 0; i < header.count; ++i) {
        if (!valid(entries + i) || (i && strcmp(entries[i - 1].spelling, entries[i].spelling) > 0)) {
            return false;
        }
    }
    size = header.count;
    return true;
}

static size_t lower_bound(const char *key) {
    size_t lo = 0, hi = size;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (strcmp(entries[mid].spelling, key) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/* Match every complete word at the next unread position. Bound each search
 * by the longest dictionary spelling. Explicit apostrophes must coincide
 * with real syllable boundaries, including when matching a prefix. */
void phrases_match(struct pinyin *ime) {
    char key[MAX_LETTERS + 1U];
    size_t end[MAX_LETTERS + 1U] = {0};
    uint32_t required = 0;
    size_t n = 0;
    ime->matches = ime->word_page = 0;
    for (size_t i = ime->offsets[ime->selected]; i < ime->length; ++i) {
        if (ime->spelling[i] == 0x27) {
            required |= 1U << n;
        } else if (n < MAX_LETTERS) {
            key[n++] = ime->spelling[i];
        } else {
            break;
        }
        end[n] = i + 1;
    }
    while (n >= 2) {
        key[n] = 0;
        required &= (1U << n) - 1U;
        for (size_t i = lower_bound(key); i < size && !strcmp(entries[i].spelling, key); ++i) {
            const uint8_t *cuts = entries[i].cuts;
            const unsigned splits = (1U << cuts[0]) | (1U << cuts[1]) | (1U << cuts[2]);
            if ((splits & required) == required && ime->matches < PHRASE_MAX) {
                ime->words[ime->matches].index = i;
                ime->words[ime->matches++].consumed = end[n];
            }
        }
        --n;
    }
}

void phrases_page(struct pinyin *ime, bool next) {
    if (next && (ime->word_page + 1U) * PHRASE_PAGE < ime->matches) {
        ++ime->word_page;
    } else if (!next && ime->word_page) {
        --ime->word_page;
    }
}

const uint16_t *phrases_get(const struct pinyin *ime, size_t position, size_t *consumed) {
    const size_t index = ime->word_page * PHRASE_PAGE + position;
    if (position >= PHRASE_PAGE || index >= ime->matches) {
        return 0;
    }
    *consumed = ime->words[index].consumed;
    return entries[ime->words[index].index].han;
}

void phrases_draw(const struct pinyin *ime, struct surface screen, int x, int y) {
    if (!ime->matches) {
        label(screen, x + 18, y + 10, "6 - 8   Words      PgUp / PgDn   Pages", 2, 0xffabc9d5);
        return;
    }
    for (size_t i = 0; i < PHRASE_PAGE; ++i) {
        size_t consumed;
        const uint16_t *word = phrases_get(ime, i, &consumed);
        if (!word) {
            break;
        }
        char label_text[15] = {(char)('6' + i), ' '};
        for (size_t j = 0; j < 4 && word[j]; ++j) {
            (void)scene_text_input_encode_utf8(word[j], (uint8_t *)label_text + 2 + 3 * j, 3);
        }
        const int left = x + 12 + WORD_STEP * (int)i;
        round_box(screen, left, y, WORD_STEP - 4, 34, 5,
            consumed == ime->length ? 0xff246487 : 0xff23425d);
        label(screen, left + 12, y + 9, label_text, 2, 0xfff2f9fa);
    }
    label(screen, x + 482, y + 9, "<", 2, ime->word_page ? 0xff7fe5c4 : 0xff527480);
    label(screen, x + 526, y + 9, ">", 2,
        (ime->word_page + 1U) * PHRASE_PAGE < ime->matches ? 0xff7fe5c4 : 0xff527480);
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
bool phrases_test(void) {
    struct pinyin ime = {0};
    size_t high = 0;
    for (size_t i = 0; i < size; ++i) {
        const struct phrase *w = entries + i;
        if (i && !strcmp(w->spelling, entries[i - 1].spelling)) {
            continue;
        }
        ime.length = strlen(w->spelling);
        memcpy(ime.spelling, w->spelling, ime.length + 1);
        phrases_match(&ime);
        if (high < ime.matches) {
            high = ime.matches;
        }
        for (size_t j = i; j < size && !strcmp(w->spelling, entries[j].spelling); ++j) {
            const size_t pos = j - i;
            if (pos >= ime.matches || ime.words[pos].index != j ||
                ime.words[pos].consumed != ime.length) {
                return false;
            }
        }
    }
    struct phrase bad = entries[0];
    bad.cuts[0] = 32;
    if (valid(&bad)) {
        return false;
    }
    bad = entries[0];
    bad.han[1] = 0xd800;
    return !valid(&bad) && high == 26 && size == 48068;
}
#endif
