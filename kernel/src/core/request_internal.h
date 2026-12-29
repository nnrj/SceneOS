#ifndef SCENE_CORE_REQUEST_INTERNAL_H
#define SCENE_CORE_REQUEST_INTERNAL_H

#include <scene/process.h>

bool scene_service_publish(unsigned id, scene_pid pid);
bool scene_service_desktop(scene_pid pid);
int64_t scene_service_lookup(uint64_t id);
int64_t scene_request_call(uint64_t operation, uint64_t peer, uintptr_t data, uint64_t value);
/* Called under the condition lock after exit or grant revocation. */
void scene_request_recheck(void);

#endif
