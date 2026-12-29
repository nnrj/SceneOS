#ifndef SCENE_ADDRESS_SPACE_H
#define SCENE_ADDRESS_SPACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A zero ID denotes the kernel root. Private IDs are never reused. */
typedef uint64_t scene_space_id;
#define SCENE_KERNEL_SPACE UINT64_C(0)
#define SCENE_USER_LIMIT (UINT64_C(1) << 47U)

bool scene_space_create(scene_space_id *id);
bool scene_space_destroy(scene_space_id id);
scene_space_id scene_space_current(void);

/* Private 4 KiB leaves only. Copy up to one page from trusted kernel memory
 * and zero the remainder before publication. USER is required. */
bool scene_space_map(
    scene_space_id id, uintptr_t address, uint64_t flags, const void *data, size_t size
);
bool scene_space_unmap(scene_space_id id, uintptr_t address);
/* Permanently drop write access to one private RW/NX leaf. */
bool scene_space_seal(scene_space_id id, uintptr_t address, bool executable);
bool scene_space_query(
    scene_space_id id, uintptr_t address, uint64_t *physical, uint64_t *flags
);
/* Trusted, disjoint kernel buffer. Validate the complete user range before
 * copying, without changing the active address space. */
bool scene_space_read(scene_space_id id, uintptr_t address, void *buffer, size_t size);
bool scene_space_write(scene_space_id id, uintptr_t address, const void *buffer, size_t size);

#endif
