#ifndef SCENE_TESTS_SMP_H
#define SCENE_TESTS_SMP_H

#include <stdbool.h>

struct scene_wait_queue;
void scene_test_wait_gap(const struct scene_wait_queue *queue);
bool scene_test_parallel_wait(void);
bool scene_test_madt(void);
bool scene_test_parallel(void);
bool scene_test_smp(void);

#endif
