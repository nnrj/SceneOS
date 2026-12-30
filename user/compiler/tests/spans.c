/* Link the exact freestanding objects destined for the kernel into a
 * process too, so invalid inputs can be exercised without a firmware shim. */
#include <scene/boot.h>
#include <scene/framebuffer.h>
#include <scene/memory.h>
#include <scene/utf8.h>

int puts(const char *text);
_Static_assert(sizeof(struct scene_boot_range) == 24, "boot range ABI");
_Static_assert(sizeof(struct scene_boot_info) == 7424, "boot info ABI");
_Static_assert(sizeof(enum scene_disk_kind) == 4, "boot disk ABI");

static struct scene_boot_info info;
static struct scene_utf8_stream decoder;
static struct scene_framebuffer frame;
static uint32_t pixels[241 * 240];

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
    puts("Kernel ranges, memory, UTF-8 and framebuffer verified");
    return 0;
}
