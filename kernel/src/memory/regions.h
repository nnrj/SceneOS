#ifndef SCENE_REGIONS_H
#define SCENE_REGIONS_H

#include <scene/abi.h>
#include <scene/address_space.h>

/* One owner thread. Zeroed on process creation. All remaining leaves are
 * private and released with the address space on normal or fault exit. */
struct scene_regions {
    uint32_t bytes[SCENE_REGION_COUNT];
    uint32_t committed;
};

int64_t scene_region_map(scene_space_id space, struct scene_regions *regions, size_t bytes);
int64_t scene_region_unmap(scene_space_id space, struct scene_regions *regions, uintptr_t base);
int64_t scene_region_seal(scene_space_id space, const struct scene_regions *regions,
    uintptr_t address, size_t length, uint64_t mode);

#endif
