#ifndef SCENE_SLAB_INTERNAL_H
#define SCENE_SLAB_INTERNAL_H

#include <stdbool.h>

/* Caller holds the memory guard. These frames have a distinct physical
 * owner and use the permanent kernel direct map. */
void *scene_slab_page_acquire(void);
bool scene_slab_page_release(void *page);

#endif
