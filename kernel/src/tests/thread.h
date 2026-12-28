#ifndef SCENE_TEST_THREAD_H
#define SCENE_TEST_THREAD_H

#include <stdbool.h>

bool scene_thread_self_test(void);
bool scene_thread_priority_self_test(void);
_Noreturn void scene_thread_guard_self_test(void);

#endif
