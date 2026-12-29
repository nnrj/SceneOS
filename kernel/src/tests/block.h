#ifndef SCENE_TESTS_BLOCK_H
#define SCENE_TESTS_BLOCK_H

#include <stdbool.h>

bool scene_block_self_test(bool virtio);
bool scene_fat_self_test(void);
bool scene_journal_self_test(void);

#endif
