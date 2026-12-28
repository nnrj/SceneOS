#ifndef SCENE_TEST_ADDRESS_SPACE_H
#define SCENE_TEST_ADDRESS_SPACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool scene_space_self_test(void);
void scene_test_space_allocation_limit(size_t count);
bool scene_test_kernel_branch(uintptr_t address, bool present);

#endif
