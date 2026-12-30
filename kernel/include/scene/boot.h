#ifndef SCENE_BOOT_H
#define SCENE_BOOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SCENE_BOOT_MAX_USABLE_REGIONS 64U
#define SCENE_BOOT_MAX_CPUS 8U
#define SCENE_BOOT_MAX_RANGES 256U

/* Half-open non-MMIO regions, including bootloader and firmware memory. */
struct scene_boot_range {
    uint64_t first, end;
    bool firmware;
};

struct scene_boot_cpu {
    uint32_t id;
    void *token;
};

struct scene_physical_region {
    uint64_t base;
    uint64_t length;
};

struct scene_framebuffer {
    volatile uint8_t *address;
    uint64_t width;
    uint64_t height;
    uint64_t pitch;
    uint16_t bits_per_pixel;
    uint8_t red_mask_size;
    uint8_t red_mask_shift;
    uint8_t green_mask_size;
    uint8_t green_mask_shift;
    uint8_t blue_mask_size;
    uint8_t blue_mask_shift;
};

enum scene_disk_kind {
    SCENE_DISK_ATA,
    SCENE_DISK_VIRTIO,
    SCENE_DISK_AHCI,
    SCENE_DISK_NONE
};

struct scene_boot_info {
    const char *bootloader_name;
    const char *bootloader_version;
    const void *rsdp;
    const struct scene_framebuffer *framebuffer;
    bool console;
    bool virtio_gpu;
    bool virgl;
    bool pci_ports;
    enum scene_disk_kind disk;
    bool usb;
    bool audio;
    unsigned network;
    const uint8_t *initramfs;
    size_t initramfs_size;
    uint64_t memory_map_entries;
    uint64_t usable_memory_bytes;
    uint64_t hhdm_offset;
    bool incomplete_map;
    size_t range_count;
    struct scene_boot_range ranges[SCENE_BOOT_MAX_RANGES];
    size_t usable_region_count;
    bool usable_regions_truncated;
    size_t cpu_count;
    struct scene_boot_cpu cpus[SCENE_BOOT_MAX_CPUS];
    struct scene_physical_region
        usable_regions[SCENE_BOOT_MAX_USABLE_REGIONS];
};

bool scene_boot_protocol_supported(void);
bool scene_boot_collect(struct scene_boot_info *info);
bool scene_boot_firmware_span(const struct scene_boot_info *info, uint64_t address, size_t size);
bool scene_boot_device_span(const struct scene_boot_info *info, uint64_t address, uint64_t size);
bool scene_boot_start_cpu(const struct scene_boot_cpu *cpu, size_t index);

#endif
