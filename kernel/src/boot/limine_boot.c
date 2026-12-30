#include <scene/abi.h>
#include <scene/boot.h>
#include <scene/arch.h>
#include <scene/memory.h>

#include <limine.h>

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t requests_start[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests")))
static volatile uint64_t base_revision[] = LIMINE_BASE_REVISION(6);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_bootloader_info_request bootloader_request = {
    .id = LIMINE_BOOTLOADER_INFO_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_executable_cmdline_request command_request = {
    .id = LIMINE_EXECUTABLE_CMDLINE_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memory_map_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_mp_request mp_request = {
    .id = LIMINE_MP_REQUEST_ID,
    .revision = 0,
    .flags = 0
};

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t requests_end[] = LIMINE_REQUESTS_END_MARKER;

static struct scene_framebuffer primary_framebuffer;

static void secondary(struct limine_mp_info *cpu) {
    scene_arch_secondary_entry(cpu->extra_argument);
}

bool scene_boot_start_cpu(const struct scene_boot_cpu *cpu, size_t index) {
    if (cpu == 0 || cpu->token == 0 || index == 0 || index >= SCENE_BOOT_MAX_CPUS) {
        return false;
    }
    struct limine_mp_info *target = cpu->token;
    if (target->lapic_id != cpu->id ||
        __atomic_load_n(&target->goto_address, __ATOMIC_ACQUIRE) != 0) {
        return false;
    }
    target->extra_argument = index;
    __atomic_store_n(&target->goto_address, secondary, __ATOMIC_RELEASE);
    return true;
}

bool scene_boot_protocol_supported(void) {
    return LIMINE_BASE_REVISION_SUPPORTED(base_revision);
}

static bool requested(const char *command, const char *option, size_t length) {
    while (command != 0 && *command != 0) {
        if (*command == ' ' || *command == '\t') {
            ++command;
            continue;
        }
        size_t n = 0;
        while (command[n] != 0 && command[n] != ' ' && command[n] != '\t') {
            ++n;
        }
        if (n == length && memcmp(command, option, n) == 0) {
            return true;
        }
        command += n;
    }
    return false;
}

/* Limine base revision 6 only maps selected physical ranges. Retain their
 * classes independently of the smaller set given to the frame allocator. */
static void remember_range(struct scene_boot_info *info, const struct limine_memmap_entry *entry) {
    if (!entry || !entry->length || entry->base > UINT64_MAX - entry->length) {
        info->incomplete_map = true;
        return;
    }
    if (entry->type == LIMINE_MEMMAP_RESERVED) {
        return;
    }
    const bool firmware = entry->type == LIMINE_MEMMAP_ACPI_RECLAIMABLE ||
        entry->type == LIMINE_MEMMAP_ACPI_NVS || entry->type == LIMINE_MEMMAP_RESERVED_MAPPED;
    const uint64_t end = entry->base + entry->length;
    if (info->range_count) {
        struct scene_boot_range *last = info->ranges + info->range_count - 1U;
        if (last->end == entry->base && last->firmware == firmware) {
            last->end = end;
            return;
        }
    }
    if (info->range_count >= SCENE_BOOT_MAX_RANGES) {
        info->incomplete_map = true;
        return;
    }
    info->ranges[info->range_count++] = (struct scene_boot_range){entry->base, end, firmware};
}

bool scene_boot_collect(struct scene_boot_info *info) {
    if (info == 0 || !scene_boot_protocol_supported()) {
        return false;
    }

    info->bootloader_name = 0;
    info->bootloader_version = 0;
    info->rsdp = 0;
    info->framebuffer = 0;
    info->console = command_request.response != 0 &&
        requested(command_request.response->cmdline, "console", 7);
    info->pci_ports = command_request.response != 0 &&
        requested(command_request.response->cmdline, "pci=ports", 9);
    const char *options = command_request.response ? command_request.response->cmdline : 0;
    info->virtio_gpu = requested(options, "video=virtio", 12);
    info->virgl = !info->virtio_gpu && requested(options, "video=virgl", 11);
    const bool virtio = requested(options, "disk=virtio", 11);
    const bool ahci = requested(options, "disk=ahci", 9);
    info->disk = virtio && ahci ? SCENE_DISK_NONE : virtio ? SCENE_DISK_VIRTIO :
        ahci ? SCENE_DISK_AHCI : SCENE_DISK_ATA;
    info->usb = command_request.response != 0 &&
        requested(command_request.response->cmdline, "input=usb", 9);
    info->audio = command_request.response != 0 &&
        requested(command_request.response->cmdline, "audio=hda", 9);
    const bool virtio_net = requested(options, "net=virtio", 10);
    const bool e1000 = requested(options, "net=e1000", 9);
    info->network = virtio_net == e1000 ? 0 : virtio_net ? SCENE_NET_VIRTIO : SCENE_NET_E1000;
    info->initramfs = 0;
    info->initramfs_size = 0;
    const struct limine_module_response *modules = module_request.response;
    if (modules != 0 && modules->module_count == 1 && modules->modules != 0 &&
        modules->modules[0] != 0) {
        info->initramfs = modules->modules[0]->address;
        info->initramfs_size = modules->modules[0]->size;
    }
    info->memory_map_entries = 0;
    info->usable_memory_bytes = 0;
    info->hhdm_offset = 0;
    info->usable_region_count = 0;
    info->usable_regions_truncated = false;
    info->incomplete_map = false;
    info->range_count = 0;
    info->cpu_count = 1;
    info->cpus[0] = (struct scene_boot_cpu){0};
    const struct limine_mp_response *mp = mp_request.response;
    if (mp != 0 && mp->cpus != 0 && (mp->flags & LIMINE_MP_RESPONSE_X86_64_X2APIC) == 0) {
        info->cpus[0].id = mp->bsp_lapic_id;
        for (uint64_t i = 0; i < mp->cpu_count && info->cpu_count < SCENE_BOOT_MAX_CPUS; ++i) {
            struct limine_mp_info *cpu = mp->cpus[i];
            if (cpu != 0 && cpu->lapic_id != mp->bsp_lapic_id && cpu->lapic_id < UINT8_MAX) {
                info->cpus[info->cpu_count++] = (struct scene_boot_cpu){
                    .id = cpu->lapic_id, .token = cpu
                };
            }
        }
    }

    if (bootloader_request.response != 0) {
        info->bootloader_name = bootloader_request.response->name;
        info->bootloader_version = bootloader_request.response->version;
    }

    if (hhdm_request.response != 0) {
        info->hhdm_offset = hhdm_request.response->offset;
    }

    if (rsdp_request.response != 0) {
        info->rsdp = rsdp_request.response->address;
    }

    if (memory_map_request.response != 0) {
        const struct limine_memmap_response *response = memory_map_request.response;
        if (!response->entries) {
            return false;
        }
        info->memory_map_entries = response->entry_count;
        for (uint64_t index = 0; index < response->entry_count; ++index) {
            const struct limine_memmap_entry *entry = response->entries[index];
            remember_range(info, entry);
            if (entry != 0 && entry->type == LIMINE_MEMMAP_USABLE) {
                info->usable_memory_bytes += entry->length;
                if (info->usable_region_count <
                    SCENE_BOOT_MAX_USABLE_REGIONS) {
                    info->usable_regions[info->usable_region_count] =
                        (struct scene_physical_region){
                            .base = entry->base,
                            .length = entry->length
                        };
                    ++info->usable_region_count;
                } else {
                    info->usable_regions_truncated = true;
                }
            }
        }
    }

    if (framebuffer_request.response != 0 &&
        framebuffer_request.response->framebuffers != 0 &&
        framebuffer_request.response->framebuffer_count != 0) {
        const struct limine_framebuffer *source =
            framebuffer_request.response->framebuffers[0];
        if (source != 0) {
            primary_framebuffer = (struct scene_framebuffer){
                .address = source->address,
                .width = source->width,
                .height = source->height,
                .pitch = source->pitch,
                .bits_per_pixel = source->bpp,
                .red_mask_size = source->red_mask_size,
                .red_mask_shift = source->red_mask_shift,
                .green_mask_size = source->green_mask_size,
                .green_mask_shift = source->green_mask_shift,
                .blue_mask_size = source->blue_mask_size,
                .blue_mask_shift = source->blue_mask_shift
            };
            info->framebuffer = &primary_framebuffer;
        }
    }

    return true;
}
