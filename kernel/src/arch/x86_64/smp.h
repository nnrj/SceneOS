#ifndef SCENE_X86_64_SMP_H
#define SCENE_X86_64_SMP_H

#include <stddef.h>
#include <stdint.h>

void scene_smp_invalidate(uintptr_t address);
uintptr_t scene_secondary_stack(size_t index);
void scene_secondary_descriptors(size_t index);
_Noreturn void scene_secondary_switch(size_t index, uintptr_t stack, uint64_t cr3);
_Noreturn void scene_secondary_main(size_t index);

#endif
