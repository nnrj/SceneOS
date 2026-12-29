#ifndef SCENE_NIC_H
#define SCENE_NIC_H

#include <scene/process.h>

/* A single trusted process services each physical queue through the BSP.
 * Only bootstrap can start, publish or retire the adapter. */
bool scene_nic_start(unsigned kind);
void scene_nic_publish(scene_pid service);
bool scene_nic_stop(void);
int64_t scene_nic_call(uint64_t operation, uintptr_t data, uint64_t size);

#endif
