#ifndef SCENE_PHRASES_H
#define SCENE_PHRASES_H

#include <pinyin.h>

#define WORD_STEP 148

bool phrases_init(void);
void phrases_match(struct pinyin *ime);
void phrases_page(struct pinyin *ime, bool next);
const uint16_t *phrases_get(const struct pinyin *ime, size_t position, size_t *consumed);
void phrases_draw(const struct pinyin *ime, struct surface screen, int x, int y);

#if defined(SCENEOS_PROGRAM_SELF_TEST)
bool phrases_test(void);
#endif
#endif
