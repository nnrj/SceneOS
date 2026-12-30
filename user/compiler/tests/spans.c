/* Link the exact freestanding objects destined for the kernel into a
 * process too, so invalid inputs can be exercised without a firmware shim. */
#include <scene/boot.h>
#include <scene/memory.h>

int puts(const char *text);
_Static_assert(sizeof(struct scene_boot_range) == 24, "boot range ABI");
_Static_assert(sizeof(struct scene_boot_info) == 7424, "boot info ABI");
_Static_assert(sizeof(enum scene_disk_kind) == 4, "boot disk ABI");

static struct scene_boot_info info;

int main(void) {
    volatile bool set = 256;
    info.disk = SCENE_DISK_AHCI;
    if (set != 1 || info.disk != 2 || SCENE_DISK_NONE != 3) return 1;
    if (scene_boot_device_span(0, 1, 1) || scene_boot_firmware_span(0, 1, 1) ||
        scene_boot_device_span(&info, 1, 1)) return 2;

    info.hhdm_offset = 4096;
    info.range_count = 2;
    info.ranges[0].first = 200;
    info.ranges[0].end = 300;
    info.ranges[0].firmware = true;
    info.ranges[1].first = 100;
    info.ranges[1].end = 200;
    info.ranges[1].firmware = true;
    if (!scene_boot_firmware_span(&info, 100, 200) ||
        scene_boot_firmware_span(&info, 99, 2) || scene_boot_firmware_span(&info, 299, 2) ||
        scene_boot_firmware_span(&info, 100, 0)) return 3;
    if (!scene_boot_device_span(&info, 1, 99) || !scene_boot_device_span(&info, 300, 8) ||
        scene_boot_device_span(&info, 98, 3) || scene_boot_device_span(&info, 299, 2)) return 4;
    info.ranges[1].end = 199;
    if (scene_boot_firmware_span(&info, 150, 100) || !scene_boot_device_span(&info, 199, 1)) return 5;
    info.ranges[1].end = 250;
    info.ranges[1].firmware = false;
    if (scene_boot_firmware_span(&info, 249, 2) || !scene_boot_firmware_span(&info, 250, 1)) return 6;
    info.hhdm_offset = UINT64_MAX - 250;
    if (!scene_boot_firmware_span(&info, 250, 1) || scene_boot_firmware_span(&info, 250, 2) ||
        scene_boot_device_span(&info, UINT64_MAX - 1, 2) ||
        scene_boot_firmware_span(&info, UINT64_MAX, 1)) return 7;
    info.hhdm_offset = 4096;
    info.incomplete_map = true;
    if (scene_boot_firmware_span(&info, 250, 1) || scene_boot_device_span(&info, 300, 1)) return 8;
    info.incomplete_map = false;
    info.range_count = SCENE_BOOT_MAX_RANGES + 1;
    if (scene_boot_firmware_span(&info, 250, 1) || scene_boot_device_span(&info, 300, 1)) return 9;
    info.range_count = 2;
    info.ranges[1].end = 100;
    if (scene_boot_firmware_span(&info, 250, 1) || scene_boot_device_span(&info, 300, 1)) return 10;

    char buf[8] = {'a', 'b', 'c', 'd'};
    if (memmove(buf + 1, buf, 4) != buf + 1 || memcmp(buf, "aabcd", 5)) return 11;
    if (memmove(buf, buf + 1, 4) != buf || memcmp(buf, "abcd", 4)) return 12;
    if (memmove(buf + 4, buf, 4) != buf + 4 || memcmp(buf, "abcdabcd", 8)) return 13;
    puts("Kernel range and memory checks passed");
    return 0;
}
