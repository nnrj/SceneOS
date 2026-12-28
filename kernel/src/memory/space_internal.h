#ifndef SCENE_SPACE_INTERNAL_H
#define SCENE_SPACE_INTERNAL_H

#include <scene/address_space.h>

/* Scheduler only, with local interrupts disabled. A thread pins its space
 * through reap, including time asleep, preempted or exited. NULL = kernel. */
struct scene_space;
struct scene_space *scene_space_pin(scene_space_id id);
void scene_space_unpin(struct scene_space *space);
void scene_space_switch(struct scene_space *space);

#endif
