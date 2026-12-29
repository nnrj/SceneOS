#include "acpi.h"
#include "apic.h"
#include "cpuid.h"
#include "../../drivers/pci_internal.h"

#include <scene/arch.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>

#define MAX_WINDOWS 32U
#define CONFIG_PAGE UINT64_C(0xffffe00000003000)
#define CAM_ADDRESS 0xcf8U
#define CAM_DATA 0xcfcU

struct __attribute__((packed)) allocation {
    uint64_t base;
    uint16_t segment;
    uint8_t first, last;
    uint32_t reserved;
};

struct __attribute__((packed)) mcfg {
    struct scene_acpi_sdt_header header;
    uint64_t reserved;
    struct allocation entries[];
};

_Static_assert(sizeof(struct allocation) == 16 && sizeof(struct mcfg) == 44, "MCFG layout");

static struct pci_window ecam[MAX_WINDOWS];
static size_t ecam_count;
static struct pci_window ports;
static const struct pci_window *windows;
static size_t window_count;
static bool use_ports;

static bool platform_span(const struct scene_boot_info *boot, uint64_t base, uint64_t size);

static uint64_t bus_address(struct pci_window w, unsigned bus) {
    /* MCFG bases always refer to bus zero, even for a nonzero first bus. */
    return w.base + ((uint64_t)bus << 20);
}

static bool parse_windows(const struct scene_boot_info *boot, const struct mcfg *table,
        struct pci_window *output, size_t *count) {
    if (!table || table->header.length < sizeof(*table) || table->reserved ||
            table->header.revision != 1) {
        return false;
    }
    const size_t bytes = table->header.length - sizeof(*table);
    const size_t n = bytes / sizeof(struct allocation);
    if (!n || n > MAX_WINDOWS || bytes % sizeof(struct allocation)) {
        return false;
    }
    const unsigned bits = x86_physical_bits();
    if (bits < 32 || bits > 52) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        const struct allocation *a = &table->entries[i];
        const struct pci_window w = {a->base, a->segment, a->first, a->last};
        if (a->reserved || !w.base || (w.base & 0xfffffU) || w.first > w.last ||
                w.base >= (UINT64_C(1) << bits)) {
            return false;
        }
        const uint64_t first = bus_address(w, w.first), end = bus_address(w, w.last + 1U);
        if (end > (UINT64_C(1) << bits) || !platform_span(boot, first, end - first)) {
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            const struct pci_window prev = output[j];
            if ((w.segment == prev.segment && w.first <= prev.last && prev.first <= w.last) ||
                    (first < bus_address(prev, prev.last + 1U) && bus_address(prev, prev.first) < end)) {
                return false;
            }
        }
        output[i] = w;
    }
    *count = n;
    return true;
}

static uint32_t in32(uint16_t port) {
    uint32_t value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

static void out32(uint16_t port, uint32_t value) {
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

static bool ports_available(void) {
    const uint64_t flags = scene_arch_interrupts_save();
    const uint32_t saved = in32(CAM_ADDRESS);
    out32(CAM_ADDRESS, 0x80000000U);
    const bool ok = in32(CAM_ADDRESS) == 0x80000000U;
    out32(CAM_ADDRESS, saved);
    scene_arch_interrupts_restore(flags);
    return ok;
}

bool pci_windows_init(const struct scene_boot_info *boot) {
    if (window_count || !boot) {
        return false;
    }
    const struct mcfg *table = (const void *)scene_acpi_find_table(boot, "MCFG");
    if (parse_windows(boot, table, ecam, &ecam_count) && !boot->pci_ports) {
        windows = ecam;
        window_count = ecam_count;
        scene_log_u64("PCI ECAM windows: ", window_count);
        return true;
    }
    if (!ports_available()) {
        return false;
    }
    scene_log_line("PCI config: CF8/CFC");
    ports = (struct pci_window){.last = 255};
    windows = &ports;
    window_count = 1;
    use_ports = true;
    return true;
}

size_t pci_window_count(void) {
    return window_count;
}

struct pci_window pci_window_at(size_t n) {
    return n < window_count ? windows[n] : (struct pci_window){0};
}

static const struct pci_window *locate(struct scene_pci_address address) {
    if (address.slot >= 32 || address.function >= 8) {
        return 0;
    }
    for (size_t i = 0; i < window_count; ++i) {
        const struct pci_window *w = &windows[i];
        if (w->segment == address.segment && address.bus >= w->first && address.bus <= w->last) {
            return w;
        }
    }
    return 0;
}

bool scene_pci_ecam(struct scene_pci_address address) {
    return !use_ports && locate(address) != 0;
}

/* Boot discovery runs on the BSP before AP startup. Later readers serialize
 * the temporary kernel mapping and the CF8/CFC selector with the memory guard. */
static bool open_view(struct pci_view *view, struct scene_pci_address address, bool edit) {
    const struct pci_window *window = locate(address);
    if (!window) {
        return false;
    }
    *view = (struct pci_view){.address = address, .writable = edit};
    if (use_ports) {
        return true;
    }
    const uint64_t physical = bus_address(*window, address.bus) +
        ((uint64_t)address.slot << 15) + ((uint64_t)address.function << 12);
    const uint64_t flags = SCENE_PAGE_DEVICE | (edit ? SCENE_PAGE_WRITABLE : 0U);
    if (!scene_paging_map(CONFIG_PAGE, physical, flags)) {
        return false;
    }
    view->page = (const volatile uint32_t *)(uintptr_t)CONFIG_PAGE;
    return true;
}

bool pci_open(struct pci_view *view, struct scene_pci_address address) {
    return open_view(view, address, false);
}

bool pci_edit(struct pci_view *view, struct scene_pci_address address) {
    return open_view(view, address, true);
}

static uint32_t selector(struct scene_pci_address addr, unsigned offset) {
    return 0x80000000U | (uint32_t)addr.bus << 16 |
        (uint32_t)addr.slot << 11 | (uint32_t)addr.function << 8 | (offset & ~3U);
}

/* Preserve adjacent write-one-to-clear status bits. Only command and MSI-X
 * control are edited as halfwords. Full writes are limited to BAR sizing. */
void pci_set16(struct pci_view *view, unsigned offset, uint16_t value) {
    if (!view->writable || (offset & 1U) || offset >= 256U) {
        scene_panic("Invalid PCI control write");
    }
    if (view->page) {
        ((volatile uint16_t *)(uintptr_t)view->page)[offset / 2U] = value;
        return;
    }
    const uint64_t flags = scene_arch_interrupts_save();
    const uint32_t saved = in32(CAM_ADDRESS);
    out32(CAM_ADDRESS, selector(view->address, offset));
    const uint16_t port = (uint16_t)(CAM_DATA + (offset & 2U));
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port) : "memory");
    out32(CAM_ADDRESS, saved);
    scene_arch_interrupts_restore(flags);
}

void pci_set_bar(struct pci_view *view, unsigned index, uint32_t value) {
    if (!view->writable || index >= 6) {
        scene_panic("Invalid PCI BAR write");
    }
    const unsigned offset = 0x10U + index * 4U;
    if (view->page) {
        ((volatile uint32_t *)(uintptr_t)view->page)[offset / 4U] = value;
        return;
    }
    const uint64_t flags = scene_arch_interrupts_save();
    const uint32_t saved = in32(CAM_ADDRESS);
    out32(CAM_ADDRESS, selector(view->address, offset));
    out32(CAM_DATA, value);
    out32(CAM_ADDRESS, saved);
    scene_arch_interrupts_restore(flags);
}

static bool platform_span(const struct scene_boot_info *boot, uint64_t base, uint64_t size) {
    if (!scene_boot_device_span(boot, base, size) || base + size > (UINT64_C(1) << x86_physical_bits())) {
        return false;
    }
    uint64_t timer;
    return !scene_arch_apic_reserved(base, base + size) &&
        (!scene_paging_translate(UINT64_C(0xffffe00000002000), &timer) ||
            base >= timer + SCENE_PAGE_SIZE || timer >= base + size);
}

bool pci_mmio_span(const struct scene_boot_info *boot, uint64_t base, uint64_t size) {
    if (!platform_span(boot, base, size)) {
        return false;
    }
    for (size_t i = 0; i < ecam_count; ++i) {
        const struct pci_window w = ecam[i];
        if (base < bus_address(w, w.last + 1U) && bus_address(w, w.first) < base + size) {
            return false;
        }
    }
    return true;
}

void pci_close(struct pci_view *view) {
    if (view->page && !scene_paging_unmap(CONFIG_PAGE, 0)) {
        scene_panic("Lost PCI configuration mapping");
    }
    view->page = 0;
}

uint32_t pci_get(const struct pci_view *view, unsigned offset) {
    if ((offset & 3U) || offset >= (view->page ? 4096U : 256U)) {
        return UINT32_MAX;
    }
    if (view->page) {
        return view->page[offset / 4U];
    }
    const uint64_t flags = scene_arch_interrupts_save();
    const uint32_t saved = in32(CAM_ADDRESS);
    out32(CAM_ADDRESS, selector(view->address, offset));
    const uint32_t result = in32(CAM_DATA);
    out32(CAM_ADDRESS, saved);
    scene_arch_interrupts_restore(flags);
    return result;
}

#if defined(SCENEOS_PCI_SELF_TEST)
bool pci_test_mcfg(const struct scene_boot_info *boot) {
    const struct mcfg *table = (const void *)scene_acpi_find_table(boot, "MCFG");
    struct pci_window parsed[MAX_WINDOWS];
    size_t n = 0;
    if (!parse_windows(boot, table, parsed, &n) || n != 1 ||
            parsed[0].first != 0 || parsed[0].last < 3) {
        return false;
    }
    union {
        struct mcfg layout;
        uint8_t bytes[sizeof(struct mcfg) + 2 * sizeof(struct allocation)];
    } copy = {0};
    struct mcfg *test = &copy.layout;
    test->header.revision = 1;
    test->header.length = sizeof(copy.bytes);
    const uint64_t base = parsed[0].base;
    test->entries[0] = (struct allocation){base, 0, 0, 1, 0};
    test->entries[1] = (struct allocation){base, 0, 2, 3, 0};
    if (!parse_windows(boot, test, parsed, &n) || n != 2 ||
            bus_address(parsed[1], 2) != base + 0x200000U) {
        return false;
    }
    const struct allocation rejected[] = {
        {base, 0, 1, 3, 0}, {base, 2, 1, 3, 0}, {base + 1, 0, 2, 3, 0},
        {base, 0, 3, 2, 0}, {base, 0, 2, 3, 1}, {UINT64_MAX << 20, 0, 2, 3, 0},
        {0x100000, 2, 0, 1, 0}
    };
    for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); ++i) {
        test->entries[1] = rejected[i];
        if (parse_windows(boot, test, parsed, &n)) {
            return false;
        }
    }
    test->header.length--;
    test->entries[1] = (struct allocation){base, 2, 2, 3, 0};
    if (parse_windows(boot, test, parsed, &n)) {
        return false;
    }
    uint64_t flags;
    struct pci_view view;
    const struct scene_pci_address zero = {0};
    if (scene_paging_map(CONFIG_PAGE, UINT64_C(1) << x86_physical_bits(), SCENE_PAGE_DEVICE) ||
            scene_paging_map_new(CONFIG_PAGE, SCENE_PAGE_DEVICE) ||
            scene_paging_map(CONFIG_PAGE, base, SCENE_PAGE_USER | SCENE_PAGE_DEVICE) ||
            scene_paging_map(0x100000U, base, SCENE_PAGE_DEVICE) ||
            scene_paging_map(CONFIG_PAGE, base, SCENE_PAGE_EXECUTABLE | SCENE_PAGE_DEVICE) ||
            !pci_open(&view, zero)) {
        return false;
    }
    uint64_t physical;
    const bool ok = boot->pci_ports ? !view.page :
        view.page && scene_paging_query_flags(CONFIG_PAGE, &flags) && flags == SCENE_PAGE_DEVICE &&
        scene_paging_translate(CONFIG_PAGE, &physical) && physical == base;
    pci_close(&view);
    return ok && !scene_paging_translate(CONFIG_PAGE, &physical);
}
#endif
