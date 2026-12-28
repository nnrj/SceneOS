#ifndef SCENE_DESCRIPTORS_H
#define SCENE_DESCRIPTORS_H

#include <stdint.h>

void scene_arch_descriptors_init(void);
uint8_t scene_arch_ist_index(uintptr_t stack_address);
/* Architecture switch path only, IF clear. Zero restores the boot entry stack. */
void scene_arch_select_kernel_stack(uintptr_t top);
uintptr_t scene_arch_kernel_stack_top(void);

#endif
