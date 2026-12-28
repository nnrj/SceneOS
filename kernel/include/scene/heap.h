#ifndef SCENE_HEAP_H
#define SCENE_HEAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SCENE_HEAP_BASE UINT64_C(0xffffc00000000000)
#define SCENE_HEAP_CAPACITY (UINT64_C(16) * 1024U * 1024U)
#define SCENE_HEAP_INITIAL_PAGES 4U

bool scene_heap_init(void);
void *scene_heap_allocate(size_t size, size_t alignment);
bool scene_heap_free(void *address);
size_t scene_heap_committed_pages(void);
size_t scene_heap_allocated_bytes(void);

#endif
