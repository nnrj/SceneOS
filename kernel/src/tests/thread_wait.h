#ifndef SCENE_TEST_THREAD_WAIT_H
#define SCENE_TEST_THREAD_WAIT_H

#include <stdbool.h>

bool scene_thread_wait_self_test(void);
bool scene_thread_deadline_self_test(void);
bool scene_thread_join_self_test(void);
bool scene_input_queue_self_test(void);

#endif
