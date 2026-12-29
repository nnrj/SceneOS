#ifndef SCENE_LIBC_AUTOMATION_H
#define SCENE_LIBC_AUTOMATION_H

#include <scene.h>

#define AI_PROTOCOL "scene.ai/1"
#define AI_ID_CAP 41U
#define AI_PATH_CAP 65U

/* One complete UTF-8 request. Reply excludes the added NUL terminator.
 * Negative values are transport errors. Check "ok" on every JSON reply. */
int ai_request(const void *message, size_t size, char reply[SCENE_REQUEST_MAX + 1],
    uint64_t deadline);

#endif
