#include <scene/boot.h>

bool scene_boot_firmware_span(const struct scene_boot_info *info, uint64_t address, size_t size) {
    if (!info || info->incomplete_map || info->range_count > SCENE_BOOT_MAX_RANGES ||
            !address || !size || address > UINT64_MAX - size || !info->hhdm_offset ||
            address + size - 1U > UINT64_MAX - info->hhdm_offset) {
        return false;
    }
    const uint64_t end = address + size;
    /* A table may straddle two adjacent entries. Never cross a gap or
     * accept a partial overlap with a non-firmware entry. */
    for (size_t i = 0; i < info->range_count; ++i) {
        const struct scene_boot_range *r = &info->ranges[i];
        if (r->first >= r->end || (!r->firmware && address < r->end && r->first < end)) {
            return false;
        }
    }
    while (address < end) {
        const uint64_t before = address;
        for (size_t i = 0; i < info->range_count; ++i) {
            const struct scene_boot_range *r = &info->ranges[i];
            if (r->firmware && r->first <= address && r->end > address) {
                address = r->end;
            }
        }
        if (before == address) {
            return false;
        }
    }
    return true;
}

bool scene_boot_device_span(const struct scene_boot_info *info, uint64_t address, uint64_t size) {
    if (!info || info->incomplete_map || !info->range_count || info->range_count > SCENE_BOOT_MAX_RANGES ||
            !size || !address || address > UINT64_MAX - size) {
        return false;
    }
    for (size_t i = 0; i < info->range_count; ++i) {
        const struct scene_boot_range *r = &info->ranges[i];
        if (r->first >= r->end || (address < r->end && r->first < address + size)) {
            return false;
        }
    }
    return true;
}
