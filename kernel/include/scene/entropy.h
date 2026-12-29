#ifndef SCENE_ENTROPY_H
#define SCENE_ENTROPY_H

#include <scene/process.h>

bool scene_entropy_start(void);
bool scene_entropy_stop(void);
int64_t scene_entropy_read(uintptr_t address, uint64_t size);

#endif
