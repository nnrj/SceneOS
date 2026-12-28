#ifndef SCENE_PROGRAM_H
#define SCENE_PROGRAM_H

#include <scene/boot.h>

bool scene_program_boot(const struct scene_boot_info *info);
void scene_program_collect(void);
int64_t scene_program_spawn_user(size_t argc, uintptr_t argv,
    bool redirect, uint64_t input, uint64_t output);

#endif
