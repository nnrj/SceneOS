/* Link the exact freestanding objects destined for the kernel into a
 * process too, so invalid inputs can be exercised without a firmware shim. */
#include <scene/boot.h>
#include <scene/framebuffer.h>
#include <scene/memory.h>
#include <scene/utf8.h>
#include "acpi.h"

int puts(const char *text);
_Static_assert(sizeof(struct scene_boot_range) == 24, "boot range ABI");
_Static_assert(sizeof(struct scene_boot_info) == 7424, "boot info ABI");
_Static_assert(sizeof(enum scene_disk_kind) == 4, "boot disk ABI");
_Static_assert(sizeof(struct scene_acpi_sdt_header) == 36, "ACPI header ABI");

static struct scene_boot_info info;
static struct scene_utf8_stream decoder;
static struct scene_framebuffer frame;
static uint32_t pixels[241 * 240];

/* Independent byte offsets exercise packed fields, including unaligned
 * 64-bit pointers. No driver-specific struct is used to create a table. */
static uint8_t firmware[256];

static void checksum(uint8_t *table, size_t size, size_t index) {
    table[index] = 0;
    unsigned sum = 0;
    for (size_t i = 0; i < size; ++i) sum += table[i];
    table[index] = (uint8_t)(0U - sum);
}

static int check_acpi(void) {
    uint8_t *rsdp = firmware + 1;
    uint8_t *root = firmware + 65;
    uint8_t *child = firmware + 129;
    info.hhdm_offset = (uintptr_t)firmware - 0x1000U;
    info.rsdp = rsdp;
    info.range_count = 1;
    info.ranges[0].first = 0x1000U;
    info.ranges[0].end = 0x1100U;
    info.ranges[0].firmware = true;
    memcpy(rsdp, "RSD PTR ", 8);
    rsdp[16] = 65;
    rsdp[17] = 16;
    checksum(rsdp, 20, 8);
    memcpy(root, "RSDT", 4);
    root[4] = 40;
    root[36] = 129;
    root[37] = 16;
    checksum(root, 40, 9);
    memcpy(child, "HPET", 4);
    child[4] = 56;
    checksum(child, 56, 9);
    if ((const uint8_t *)scene_acpi_find_table(&info, "HPET") != child ||
        scene_acpi_find_table(&info, "APIC")) return 22;
    rsdp[15] = 2;
    rsdp[20] = 36;
    rsdp[24] = 65;
    rsdp[25] = 16;
    checksum(rsdp, 20, 8);
    checksum(rsdp, 36, 32);
    root[0] = 'X';
    root[4] = 44;
    checksum(root, 44, 9);
    if ((const uint8_t *)scene_acpi_find_table(&info, "HPET") != child) return 23;
    child[9]++;
    if (scene_acpi_find_table(&info, "HPET")) return 24;
    child[9]--;
    root[4] = 43;
    checksum(root, 43, 9);
    if (scene_acpi_find_table(&info, "HPET")) return 25;
    root[4] = 44;
    root[40] = 1;
    checksum(root, 44, 9);
    if (scene_acpi_find_table(&info, "HPET")) return 26;
    root[40] = 0;
    checksum(root, 44, 9);
    info.ranges[0].end = 0x1000U + 129 + 55;
    if (scene_acpi_find_table(&info, "HPET")) return 27;
    info.ranges[0].end++;
    if ((const uint8_t *)scene_acpi_find_table(&info, "HPET") != child) return 28;
    rsdp[32]++;
    if (scene_acpi_find_table(&info, "HPET")) return 29;
    return 0;
}

static int check_text(void) {
    uint8_t buf[4] = {1, 2, 3, 4};
    uint32_t out[2];
    if (scene_text_input_encode_utf8(0xd800, buf, 4) ||
        scene_text_input_encode_utf8(0x110000, buf, 4) ||
        scene_text_input_encode_utf8(0x1f680, buf, 3) || buf[0] != 1) return 14;
    if (scene_text_input_encode_utf8(0x1f680, buf, 4) != 4 || buf[0] != 0xf0 ||
        buf[1] != 0x9f || buf[2] != 0x9a || buf[3] != 0x80) return 15;
    for (int i = 0; i < 4; i++) {
        if (scene_utf8_feed(&decoder, buf[i], out) != (size_t)(i == 3)) return 16;
    }
    if (out[0] != 0x1f680 || scene_utf8_finish(&decoder, out)) return 17;
    if (scene_utf8_feed(&decoder, 0xe4, out) ||
        scene_utf8_feed(&decoder, 'x', out) != 2 || out[0] != SCENE_UTF8_INVALID || out[1] != 'x') return 18;
    if (scene_utf8_feed(&decoder, 0xe4, out) || scene_utf8_feed(&decoder, 0xb8, out) ||
        scene_utf8_finish(&decoder, out) != 1 || out[0] != SCENE_UTF8_INVALID) return 19;
    return 0;
}

static int check_frame(void) {
    frame.address = (uint8_t *)pixels;
    frame.width = 240;
    frame.height = 240;
    frame.pitch = 241 * 4;
    frame.red_mask_size = frame.green_mask_size = frame.blue_mask_size = 8;
    frame.red_mask_shift = 16;
    frame.green_mask_shift = 8;
    pixels[240] = UINT32_MAX;
    scene_framebuffer_draw_boot_scene(&frame);
    if (pixels[0]) return 20;
    frame.bits_per_pixel = 32;
    scene_framebuffer_draw_boot_scene(&frame);
    if (pixels[0] != 0x142f4a || pixels[240] != UINT32_MAX ||
        pixels[241 * 40 + 48] != 0x1a68a6 || pixels[241 * 76 + 48] != 0xeef4fa ||
        pixels[241 * 120 + 80] != 0x45b5aa || pixels[241 * 192] != 0x0c1826) return 21;
    return 0;
}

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
    int error = check_text();
    if (error) return error;
    error = check_frame();
    if (error) return error;
    error = check_acpi();
    if (error) return error;
    puts("Kernel ranges, memory, UTF-8, framebuffer and ACPI verified");
    return 0;
}
