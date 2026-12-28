#ifndef SCENE_TESTS_PROGRAM_H
#define SCENE_TESTS_PROGRAM_H

#include <scene/boot.h>
#include <scene/image.h>

bool scene_program_self_test(const struct scene_boot_info *info,
    const struct scene_initramfs *root);

#endif
