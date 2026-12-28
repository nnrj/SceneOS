#ifndef SCENE_SLAB_H
#define SCENE_SLAB_H

#include <stdbool.h>
#include <stddef.h>

struct scene_slab_page;

/* Initialize once at a stable address. Keep fields private to the allocator. */
struct scene_slab_cache {
    size_t size;
    size_t alignment;
    struct scene_slab_page *partial;
    struct scene_slab_page *full;
};

#define SCENE_SLAB_CACHE(type) { .size = sizeof(type), .alignment = _Alignof(type) }

struct scene_slab_stats {
    size_t pages;
    size_t objects;
};

void *scene_slab_allocate(struct scene_slab_cache *cache);
bool scene_slab_free(struct scene_slab_cache *cache, void *object);
struct scene_slab_stats scene_slab_stats(void);

#endif
