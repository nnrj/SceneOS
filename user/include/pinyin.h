#ifndef SCENE_PINYIN_H
#define SCENE_PINYIN_H

#include <draw.h>
#include <stdbool.h>
#include <stddef.h>

#define IME_PAGE 5U
#define IME_LIMIT 28U
#define IME_OUTPUT (IME_LIMIT * 3U + 1U)
#define IME_PANEL_WIDTH 568
#define IME_PANEL_HEIGHT 120
#define PHRASE_PAGE 3U
#define PHRASE_MAX 32U

struct pinyin {
    bool enabled;
    char spelling[IME_LIMIT + 1U];
    size_t length;
    size_t selected;
    uint32_t prefix[IME_LIMIT];
    size_t offsets[IME_LIMIT + 1U];
    size_t previous[IME_LIMIT + 1U];
    size_t consumed;
    size_t entry;
    size_t page;
    struct {
        size_t index, consumed;
    } words[PHRASE_MAX];
    size_t matches, word_page;
};

bool pinyin_init(void);
#if defined(SCENEOS_PROGRAM_SELF_TEST)
bool pinyin_test(void);
#endif
void pinyin_cancel(struct pinyin *ime);
/* True consumes the key. A nonempty UTF-8 output commits the entire edit.
 * The caller owns the state and resets it on focus changes. */
bool pinyin_key(struct pinyin *ime, uint32_t key, char out[IME_OUTPUT]);
bool pinyin_click(struct pinyin *ime, int x, int y, int width, int baseline, char out[IME_OUTPUT]);
void pinyin_panel(const struct pinyin *ime, struct surface screen, int baseline);

#endif
