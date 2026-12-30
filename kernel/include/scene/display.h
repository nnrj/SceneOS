#ifndef SCENE_DISPLAY_H
#define SCENE_DISPLAY_H

#include <scene/boot.h>
#include <scene/process.h>

/* Only the trusted desktop launched by init receives display/input access.
 * Process IDs are never reused. No framebuffer address crosses the ABI. */
bool scene_display_init(const struct scene_framebuffer *framebuffer);
bool scene_display_start_gpu(bool virgl);
bool scene_display_lost(void);
void scene_display_grant(scene_pid pid);
int64_t scene_display_compose(uintptr_t address, uint64_t count, uint64_t width, uint64_t height,
    bool spatial);
int64_t scene_display_call(uint64_t number, uintptr_t address, uint64_t deadline, uint64_t options);

#endif
