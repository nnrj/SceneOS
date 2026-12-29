#include <cells.h>
#include <pinyin.h>
#include "phrases.h"
#include <scene.h>
#include <scene/utf8.h>
#include <string.h>

#define MAX_KEYS 512U
#define MAX_PAIRS 65536U
#define STEP 88

struct syllable {
    char name[8];
    uint32_t start;
    uint32_t count;
};

struct header {
    char magic[4];
    uint32_t keys;
    uint32_t pairs;
    uint32_t reserved;
};

_Static_assert(sizeof(struct header) == 16 && sizeof(struct syllable) == 16, "Pinyin index layout");

static struct syllable dictionary[MAX_KEYS];
static uint16_t characters[MAX_PAIRS];
static size_t dictionary_size;

static bool load_table(int fd) {
    struct header h;
    uint8_t extra;
    if (!read_exact(fd, &h, sizeof(h)) || memcmp(h.magic, "PY01", 4) != 0 ||
        h.keys == 0 || h.keys > MAX_KEYS || h.pairs == 0 || h.pairs > MAX_PAIRS ||
        h.reserved != 0 || !read_exact(fd, dictionary, h.keys * sizeof(*dictionary)) ||
        !read_exact(fd, characters, h.pairs * sizeof(*characters)) || read(fd, &extra, 1) != 0) {
        return false;
    }
    size_t start = 0;
    for (size_t i = 0; i < h.keys; ++i) {
        const struct syllable *item = &dictionary[i];
        if (!item->name[0] || item->name[7] || item->start != start ||
            !item->count || item->count > h.pairs - start ||
            (i != 0 && strcmp(dictionary[i - 1U].name, item->name) >= 0)) {
            return false;
        }
        for (size_t j = 0; item->name[j]; ++j) {
            if (item->name[j] < 'a' || item->name[j] > 'z') {
                return false;
            }
        }
        start += item->count;
    }
    if (start != h.pairs) {
        return false;
    }
    for (size_t i = 0; i < h.pairs; ++i) {
        if (characters[i] < 0x3400U || characters[i] > 0x9fffU ||
            cell_width(characters[i]) != 2U) {
            return false;
        }
    }
    dictionary_size = h.keys;
    return true;
}

bool pinyin_init(void) {
    const int fd = open("/share/pinyin.bin", SCENE_O_RDONLY);
    if (fd < 0) {
        return false;
    }
    const bool valid = load_table(fd);
    return close(fd) == 0 && valid && phrases_init();
}

void pinyin_cancel(struct pinyin *ime) {
    *ime = (struct pinyin){.enabled = ime->enabled};
}

static size_t lookup(const char *text, size_t length) {
    char key[8] = {0};
    memcpy(key, text, length);
    size_t low = 0;
    size_t high = dictionary_size;
    while (low < high) {
        const size_t mid = low + (high - low) / 2U;
        const int cmp = strcmp(dictionary[mid].name, key);
        if (cmp == 0) {
            return mid;
        }
        if (cmp < 0) {
            low = mid + 1U;
        } else {
            high = mid;
        }
    }
    return dictionary_size;
}

/* Prefer a complete segmentation with the fewest syllables. At equal cost
 * the longest initial match wins. An apostrophe enforces a boundary. While
 * the suffix is incomplete, keep the longest valid first syllable usable. */
static void segment(struct pinyin *ime) {
    const size_t start = ime->offsets[ime->selected];
    size_t cost[IME_LIMIT + 1U];
    phrases_match(ime);
    ime->page = 0;
    ime->consumed = 0;
    ime->entry = dictionary_size;
    cost[ime->length] = 0;
    for (size_t end = ime->length; end > start; --end) {
        const size_t i = end - 1U;
        cost[i] = SIZE_MAX;
        for (size_t n = 1; n <= 7U && i + n <= ime->length; ++n) {
            if (ime->spelling[i + n - 1U] == 0x27) {
                break;
            }
            const size_t index = lookup(&ime->spelling[i], n);
            if (index == dictionary_size) {
                continue;
            }
            const size_t next = i + n + (ime->spelling[i + n] == 0x27 ? 1U : 0U);
            const size_t path = cost[next] == SIZE_MAX ? SIZE_MAX : cost[next] + 1U;
            if (path <= cost[i]) {
                cost[i] = path;
                if (i == start) {
                    ime->entry = index;
                    ime->consumed = next;
                }
            }
        }
    }
}

static size_t encode_prefix(const struct pinyin *ime, char *out) {
    size_t length = 0;
    for (size_t i = 0; i < ime->selected; ++i) {
        length += scene_text_input_encode_utf8(ime->prefix[i], (uint8_t *)&out[length], 3U);
    }
    out[length] = 0;
    return length;
}

static void select_text(struct pinyin *ime, const uint16_t *text, size_t n, size_t end, char *out) {
    const size_t previous = ime->selected;
    if (!n || previous + n > IME_LIMIT || end <= ime->offsets[previous] || end > ime->length) {
        return;
    }
    for (size_t i = 0; i < n; ++i) {
        ime->prefix[ime->selected++] = text[i];
    }
    ime->previous[ime->selected] = previous;
    ime->offsets[ime->selected] = end;
    if (end == ime->length) {
        (void)encode_prefix(ime, out);
        pinyin_cancel(ime);
    } else {
        segment(ime);
    }
}

static void select_word(struct pinyin *ime, size_t position, char *out) {
    size_t end;
    const uint16_t *text = phrases_get(ime, position, &end);
    if (text) {
        size_t n = 0;
        while (n < 4 && text[n]) {
            ++n;
        }
        select_text(ime, text, n, end, out);
    }
}

static void select_item(struct pinyin *ime, size_t position, char *out) {
    if (ime->entry >= dictionary_size || ime->consumed == 0) {
        return;
    }
    const struct syllable *item = &dictionary[ime->entry];
    const size_t index = ime->page * IME_PAGE + position;
    if (index >= item->count) {
        return;
    }
    select_text(ime, characters + item->start + index, 1, ime->consumed, out);
}

static void change_page(struct pinyin *ime, bool next) {
    if (ime->entry < dictionary_size && ime->consumed != 0) {
        if (next && (ime->page + 1U) * IME_PAGE < dictionary[ime->entry].count) {
            ++ime->page;
        } else if (!next && ime->page > 0) {
            --ime->page;
        }
    }
}

bool pinyin_key(struct pinyin *ime, uint32_t key, char out[IME_OUTPUT]) {
    out[0] = 0;
    if (!ime->enabled) {
        return false;
    }
    if ((key >= 'a' && key <= 'z') ||
        (key == 0x27 && ime->length && ime->spelling[ime->length - 1U] != 0x27)) {
        if (ime->length < IME_LIMIT) {
            ime->spelling[ime->length++] = (char)key;
            ime->spelling[ime->length] = 0;
            segment(ime);
        }
    } else if (!ime->length) {
        return false;
    } else if (key == 27 || key == 3) {
        pinyin_cancel(ime);
    } else if (key == '\b') {
        if (ime->selected != 0) {
            ime->selected = ime->previous[ime->selected];
        } else {
            ime->spelling[--ime->length] = 0;
        }
        segment(ime);
    } else if (key == '\n') {
        const size_t n = encode_prefix(ime, out);
        const size_t offset = ime->offsets[ime->selected];
        memcpy(out + n, ime->spelling + offset, ime->length - offset + 1U);
        pinyin_cancel(ime);
    } else if (key == ' ' || (key >= '1' && key < '1' + IME_PAGE)) {
        select_item(ime, key == ' ' ? 0 : key - '1', out);
    } else if (key >= '6' && key < '6' + PHRASE_PAGE) {
        select_word(ime, key - '6', out);
    } else if (key == SCENE_SPECIAL_PAGE_DOWN || key == SCENE_SPECIAL_PAGE_UP) {
        phrases_page(ime, key == SCENE_SPECIAL_PAGE_DOWN);
    } else if (key == '-' || key == SCENE_SPECIAL_LEFT || key == SCENE_SPECIAL_UP) {
        change_page(ime, false);
    } else if (key == '=' || key == SCENE_SPECIAL_RIGHT || key == SCENE_SPECIAL_DOWN) {
        change_page(ime, true);
    } else if (key == 4) {
        pinyin_cancel(ime);
        return false;
    }
    return true;
}

bool pinyin_click(struct pinyin *ime, int x, int y, int width, int baseline, char out[IME_OUTPUT]) {
    out[0] = 0;
    const int left = (width - IME_PANEL_WIDTH) / 2;
    const int top = baseline - IME_PANEL_HEIGHT;
    if (!ime->length || x < left || x >= left + IME_PANEL_WIDTH || y < top || y >= baseline) {
        return false;
    }
    const int local = x - left - 12;
    if (y >= top + 34 && y < top + 68 && local >= 0) {
        if (local < (int)PHRASE_PAGE * WORD_STEP && local % WORD_STEP < WORD_STEP - 4) {
            select_word(ime, (size_t)local / WORD_STEP, out);
        } else if (local >= 456 && local < 544) {
            phrases_page(ime, local >= 500);
        }
    } else if (y >= top + 78 && y < top + 112 && local >= 0) {
        if (local < (int)IME_PAGE * STEP) {
            select_item(ime, (size_t)local / STEP, out);
        } else if (local >= 456 && local < 544) {
            change_page(ime, local >= 500);
        }
    }
    return true;
}

void pinyin_panel(const struct pinyin *ime, struct surface screen, int baseline) {
    if (!ime->length) {
        return;
    }
    const int x = (screen.width - IME_PANEL_WIDTH) / 2;
    int y = baseline - IME_PANEL_HEIGHT;
    round_box(screen, x, y, IME_PANEL_WIDTH, IME_PANEL_HEIGHT, 9, 0xff112f43);
    char preview[IME_OUTPUT];
    const size_t n = encode_prefix(ime, preview);
    const size_t offset = ime->offsets[ime->selected];
    memcpy(preview + n, ime->spelling + offset, ime->length - offset + 1U);
    /* Long selections scroll horizontally to keep the active syllable visible. */
    const size_t total = ime->selected * 2U + ime->length - offset;
    const size_t skip = total > 42U ? (total - 42U + 1U) / 2U : 0;
    label(screen, x + 18, y + 10, preview + 3U * skip, 2, 0xff7fe5c4);
    phrases_draw(ime, screen, x, y + 34);
    y += 44;
    if (ime->entry >= dictionary_size || ime->consumed == 0) {
        label(screen, x + 18, y + 44, "Enter  Latin     Esc  Cancel", 2, 0xffabc9d5);
        return;
    }
    const struct syllable *item = &dictionary[ime->entry];
    for (size_t i = 0; i < IME_PAGE; ++i) {
        const size_t index = ime->page * IME_PAGE + i;
        if (index >= item->count) {
            break;
        }
        char candidate[6] = {(char)('1' + i), ' ', 0, 0, 0, 0};
        (void)scene_text_input_encode_utf8(characters[item->start + index],
            (uint8_t *)candidate + 2, 3);
        const int left = x + 12 + STEP * (int)i;
        round_box(screen, left, y + 34, STEP - 4, 34, 5, i ? 0xff183448 : 0xff276255);
        label(screen, left + 16, y + 43, candidate, 2, 0xfff2f9fa);
    }
    label(screen, x + 482, y + 43, "<", 2, ime->page ? 0xff7fe5c4 : 0xff527480);
    label(screen, x + 526, y + 43, ">", 2,
        (ime->page + 1U) * IME_PAGE < item->count ? 0xff7fe5c4 : 0xff527480);
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
static bool sequence(const char *input, const char *expected) {
    struct pinyin ime = {.enabled = true};
    char out[IME_OUTPUT];
    for (size_t i = 0; input[i]; ++i) {
        if (!pinyin_key(&ime, (uint8_t)input[i], out) || (out[0] && input[i + 1])) {
            return false;
        }
    }
    if (ime.length || strcmp(out, expected)) {
        puts("Pinyin sequence mismatch");
        puts(expected);
        puts(out);
        return false;
    }
    return true;
}

static bool word_test(void) {
    if (!phrases_test()) {
        return false;
    }
    puts("Pinyin lookup and prefix order for 48068 phrases: verified");
    if (!sequence("nihaoshijie66", "你好世界") ||
        !sequence("nihaoshijie6\b66", "你好世界") || !sequence("nihaoshijie  6", "你好世界") ||
        !sequence("shijienihao6  ", "世界你好") || !sequence("nihaoshijie6\n", "你好shijie") ||
        !sequence("xi'an6", "西安") || !sequence("caozuoxitong6", "操作系统") ||
        !sequence("chongqing6", "重庆") || !sequence("lvewei6", "略微") ||
        !sequence("beijing7", "背景") || !sequence("jintian'dianying66", "今天电影")) {
        return false;
    }
    struct pinyin ime = {.enabled = true};
    char out[IME_OUTPUT];
    const char *bad = "nih'ao";
    for (size_t i = 0; bad[i]; ++i) {
        (void)pinyin_key(&ime, (uint8_t)bad[i], out);
    }
    if (ime.matches) {
        return false;
    }
    pinyin_cancel(&ime);
    const char *many = "shishi";
    for (size_t i = 0; many[i]; ++i) {
        (void)pinyin_key(&ime, (uint8_t)many[i], out);
    }
    if (!pinyin_key(&ime, SCENE_SPECIAL_PAGE_DOWN, out) || ime.word_page != 1 || ime.page) {
        return false;
    }
    return pinyin_key(&ime, '6', out) && !strcmp(out, "实时") && !ime.length;
}

/* Exercise the installed data through the same segmentation and commit
 * paths as the desktop, including the final partial candidate pages. */
bool pinyin_test(void) {
    char out[IME_OUTPUT];
    struct pinyin ime = {.enabled = true};
    for (size_t i = 0; i < dictionary_size; ++i) {
        const struct syllable *item = &dictionary[i];
        for (size_t j = 0; item->name[j]; ++j) {
            if (!pinyin_key(&ime, (uint8_t)item->name[j], out) || out[0]) {
                return false;
            }
        }
        if (ime.entry != i || ime.consumed != ime.length) {
            return false;
        }
        for (size_t j = 0; j < item->count; ++j) {
            if (j && j % IME_PAGE == 0) {
                (void)pinyin_key(&ime, '=', out);
            }
            struct pinyin copy = ime;
            uint8_t bytes[4] = {0};
            if (!pinyin_key(&copy, '1' + (uint32_t)(j % IME_PAGE), out) || copy.length ||
                scene_text_input_encode_utf8(characters[item->start + j], bytes, 3) != 3 ||
                memcmp(bytes, out, sizeof(bytes)) != 0) {
                return false;
            }
        }
        pinyin_cancel(&ime);
    }
    for (size_t i = 0; i <= IME_LIMIT; ++i) {
        (void)pinyin_key(&ime, 'a', out);
    }
    if (ime.length != IME_LIMIT) {
        return false;
    }
    for (size_t i = 0; i < IME_LIMIT; ++i) {
        (void)pinyin_key(&ime, ' ', out);
    }
    if (strlen(out) != IME_OUTPUT - 1U || ime.length) {
        return false;
    }
    (void)pinyin_key(&ime, 'l', out);
    (void)pinyin_key(&ime, 'v', out);
    (void)pinyin_key(&ime, '3', out);
    if (strcmp(out, "\xe7\xbb\xbf") != 0) {
        return false;
    }
    (void)pinyin_key(&ime, 'q', out);
    (void)pinyin_key(&ime, 'z', out);
    (void)pinyin_key(&ime, '\n', out);
    return !ime.length && strcmp(out, "qz") == 0 && word_test();
}
#endif
