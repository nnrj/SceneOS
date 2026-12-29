#ifndef SCENE_AUDIO_H
#define SCENE_AUDIO_H

#include <scene/process.h>

bool scene_audio_start(void);
void scene_audio_collect(void);
void scene_audio_release(scene_pid pid);
int64_t scene_audio_call(uint64_t operation, uint64_t value, uint64_t count);

#if defined(SCENEOS_AUDIO_SELF_TEST)
void scene_test_audio_results(void);
#endif

#endif
