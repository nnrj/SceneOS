#ifndef SCENE_PHYSICAL_H
#define SCENE_PHYSICAL_H

#include <scene/boot.h>

#include <stdbool.h>
#include <stdint.h>

#define SCENE_PAGE_SIZE UINT64_C(4096)
#define SCENE_PHYSICAL_EARLY_RANGES 64U

bool scene_physical_init(const struct scene_boot_info *boot_info);
/* Permanently exclude every touched frame, before or after init. */
bool scene_physical_reserve(uint64_t base, uint64_t length);
/* Alignment is a power of two in frames. Release the exact original run. */
bool scene_physical_allocate_contiguous(size_t count, size_t alignment_pages,
    uint64_t *physical_address);
bool scene_physical_free_contiguous(uint64_t physical_address, size_t count);
bool scene_physical_allocate(uint64_t *physical_address);
bool scene_physical_free(uint64_t physical_address);
uint64_t scene_physical_free_pages(void);
uint64_t scene_physical_metadata_pages(void);
uint64_t scene_physical_reserved_pages(void);

#endif
