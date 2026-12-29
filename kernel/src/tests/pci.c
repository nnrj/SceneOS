#include "pci.h"
#include "../arch/x86_64/acpi.h"
#include "../drivers/pci_internal.h"

#include <scene/cpu.h>
#include <scene/heap.h>
#include <scene/pci_driver.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/paging.h>
#include <scene/physical.h>

static void checksum(uint8_t *bytes, unsigned size, unsigned where) {
    bytes[where] = 0;
    uint8_t sum = 0;
    for (unsigned i = 0; i < size; ++i) {
        sum = (uint8_t)(sum + bytes[i]);
    }
    bytes[where] = (uint8_t)(0U - sum);
}

static bool firmware_test(void) {
    static struct scene_boot_info info;
    uint8_t memory[256] = {0};
    uint8_t *rsdp = memory, *root = memory + 64, *entry = memory + 128;
    info.hhdm_offset = (uintptr_t)memory - 4096U;
    info.rsdp = rsdp;
    info.ranges[0] = (struct scene_boot_range){4096, 4100, true};
    info.ranges[1] = (struct scene_boot_range){4100, 4352, true};
    info.range_count = 2;
    memcpy(rsdp, "RSD PTR ", 8);
    rsdp[15] = 2;
    rsdp[20] = 36;
    rsdp[24] = 64;
    rsdp[25] = 16;
    checksum(rsdp, 20, 8);
    checksum(rsdp, 36, 32);
    memcpy(root, "XSDT", 4);
    root[4] = 44;
    root[36] = 128;
    root[37] = 16;
    checksum(root, 44, 9);
    memcpy(entry, "TEST", 4);
    entry[4] = 36;
    checksum(entry, 36, 9);
    if ((const void *)scene_acpi_find_table(&info, "TEST") != entry ||
            scene_boot_firmware_span(&info, UINT64_MAX - 1, 2) ||
            scene_boot_device_span(&info, UINT64_MAX - 1, 2) ||
            scene_boot_device_span(&info, 4095, 2) ||
            !scene_boot_device_span(&info, 4352, 1)) {
        return false;
    }
    info.ranges[1].first++;
    if (scene_acpi_find_table(&info, "TEST")) {
        return false;
    }
    info.ranges[1].first--;
    info.ranges[1].firmware = false;
    if (scene_acpi_find_table(&info, "TEST")) {
        return false;
    }
    info.ranges[1].firmware = true;
    entry[9]++;
    if (scene_acpi_find_table(&info, "TEST")) {
        return false;
    }
    entry[9]--;
    root[4] = 45;
    checksum(root, 45, 9);
    if (scene_acpi_find_table(&info, "TEST")) {
        return false;
    }
    root[4] = 44;
    root[43] = 255;
    checksum(root, 44, 9);
    if (scene_acpi_find_table(&info, "TEST")) {
        return false;
    }
    root[43] = 0;
    checksum(root, 44, 9);
    rsdp[32]++;
    if (scene_acpi_find_table(&info, "TEST")) {
        return false;
    }
    rsdp[32]--;
    info.incomplete_map = true;
    return !scene_boot_device_span(&info, 4352, 1) && !scene_acpi_find_table(&info, "TEST");
}

static bool layout_test(void) {
    const uint32_t values[] = {0x3f9U, 0xabc0000cU, 0x15U, 0x30002U, 0, 0xf0000000U};
    struct scene_pci_bar bars[6] = {0};
    if (!pci_decode_bars(values, 6, bars) || bars[0].address != 0x3f8 ||
            bars[0].kind != SCENE_PCI_IO || bars[1].kind != SCENE_PCI_MEMORY64 ||
            bars[1].address != UINT64_C(0x15abc00000) || !bars[1].prefetch ||
            bars[2].kind != SCENE_PCI_UNUSED || bars[3].kind != SCENE_PCI_MEMORY_LOW ||
            bars[4].kind || bars[5].kind != SCENE_PCI_MEMORY32 ||
            pci_decode_bars(values, 2, bars) || pci_decode_bars(values, 7, bars)) {
        return false;
    }
    uint32_t config[64] = {0};
    struct pci_view view = {.page = config};
    struct scene_pci_function f = {.status = 16};
    config[0x34 / 4] = 0x40;
    config[0x40 / 4] = 0x6011;
    config[0x60 / 4] = 0x8005;
    config[0x80 / 4] = 0x10;
    pci_capabilities(&view, &f);
    if (f.msix != 0x40 || f.msi != 0x60 || f.express != 0x80 || f.malformed_caps) {
        return false;
    }
    const uint8_t invalid[] = {0x60, 0x34, 0x49, 0x44, 0xfc};
    config[63] = 0x11;
    for (size_t i = 0; i < sizeof(invalid); ++i) {
        f = (struct scene_pci_function){.status = 16};
        config[0x80 / 4] = (uint32_t)invalid[i] << 8 | 0x10U;
        pci_capabilities(&view, &f);
        if (f.msi || f.msix || f.express || !f.malformed_caps) {
            return false;
        }
    }
    return true;
}

static bool reads[SCENE_BOOT_MAX_CPUS];

static void read_ids(size_t cpu, void *unused) {
    (void)unused;
    for (size_t n = 0; n < scene_pci_count(); ++n) {
        const struct scene_pci_function *f = scene_pci_at((n + cpu) % scene_pci_count());
        uint32_t value;
        if (!scene_pci_read32(f, 0, &value) || value != ((uint32_t)f->device << 16 | f->vendor)) {
            return;
        }
    }
    reads[cpu] = true;
}

static char *hex(char *p, uint64_t v, unsigned width) {
    for (unsigned i = width; i; --i, v >>= 4) {
        p[i - 1U] = "0123456789abcdef"[v & 15U];
    }
    return p + width;
}

static char *address(char *p, struct scene_pci_address a) {
    p = hex(p, a.segment, 4);
    *p++ = ':';
    p = hex(p, a.bus, 2);
    *p++ = ':';
    p = hex(p, a.slot, 2);
    *p++ = '.';
    p = hex(p, a.function, 1);
    *p++ = ' ';
    return p;
}

static void report(const struct scene_pci_function *f) {
    char line[80] = "BDF ";
    char *p = address(line + 4, f->address);
    p = hex(p, f->vendor, 4);
    *p++ = ':';
    p = hex(p, f->device, 4);
    *p++ = ' ';
    p = hex(p, f->class_code, 2);
    p = hex(p, f->subclass, 2);
    p = hex(p, f->interface, 2);
    *p++ = ' ';
    p = hex(p, f->header, 2);
    *p++ = ' ';
    p = hex(p, f->primary, 2);
    p = hex(p, f->secondary, 2);
    p = hex(p, f->subordinate, 2);
    *p = 0;
    scene_log_line(line);
    for (unsigned i = 0; i < 6; ++i) {
        const struct scene_pci_bar *bar = &f->bars[i];
        if (!bar->kind || !bar->address) {
            continue;
        }
        memcpy(line, "BAR ", 4);
        p = address(line + 4, f->address);
        p = hex(p, i, 1);
        *p++ = ' ';
        *p++ = bar->kind == SCENE_PCI_IO ? 'i' : bar->kind == SCENE_PCI_MEMORY64 ? 'q' : 'm';
        *p++ = bar->prefetch ? 'p' : '-';
        *p++ = ' ';
        p = hex(p, bar->address, 16);
        *p = 0;
        scene_log_line(line);
    }
}

static void no_work(void *unused) {
    (void)unused;
}

static bool vectors(const struct scene_pci_function *usb, bool *msix) {
    uint32_t table, pending, control;
    if (!scene_pci_read32(usb, usb->msix, &control) ||
            !scene_pci_read32(usb, usb->msix + 4U, &table) ||
            !scene_pci_read32(usb, usb->msix + 8U, &pending)) {
        return false;
    }
    const scene_pci_handle handle = scene_pci_claim(usb);
    if (!handle || scene_pci_region(handle, table & 7U, table & ~7U, 1) ||
            scene_pci_region(handle, pending & 7U, pending & ~7U, 1) ||
            scene_pci_msix_detach(handle) || scene_pci_msix_attach(handle, 0, 0)) {
        return false;
    }
    if (scene_pci_msix_attach(handle, no_work, 0)) {
        *msix = true;
        uint32_t now;
        if (scene_pci_release(handle) || scene_pci_msix_attach(handle, no_work, 0) ||
                !scene_pci_read32(usb, usb->msix, &now) || !(now & 0x80000000U) ||
                !scene_pci_msix_detach(handle) || scene_pci_msix_detach(handle) ||
                !scene_pci_read32(usb, usb->msix, &now) || now != control) {
            return false;
        }
        scene_log_line("PCI MSI-X ownership and restoration: verified");
    }
    return scene_pci_release(handle);
}

static bool resources(void) {
    const struct scene_pci_function *f = 0;
    for (size_t i = 0; i < scene_pci_count(); ++i) {
        const struct scene_pci_function *candidate = scene_pci_at(i);
        if (candidate->vendor == 0x1b36 && candidate->device == 5 &&
                candidate->address.slot == 10 && !candidate->address.bus) {
            f = candidate;
        }
    }
    if (!f || scene_pci_claim(scene_pci_at(0)) || scene_pci_claim(0)) {
        return false;
    }
    uint32_t before[7];
    for (unsigned i = 0; i < 7; ++i) {
        if (!scene_pci_read32(f, i ? 12U + i * 4U : 4U, &before[i])) {
            return false;
        }
    }
    const size_t heap = scene_heap_allocated_bytes();
    const scene_pci_handle handle = scene_pci_claim(f);
    const uint64_t size = scene_pci_bar_size(handle, 2);
    if (!handle || scene_pci_claim(f) || size != 16U * 1024U * 1024U ||
            scene_pci_bar_size(handle, 1) || scene_pci_bar_size(handle, 3) ||
            scene_pci_bar_size(handle, 6) || scene_pci_region(handle, 2, UINT64_MAX, 1) ||
            scene_pci_region(handle, 2, size - 1, 2) || scene_pci_region(handle, 2, 0, 0) ||
            scene_pci_master(handle, true)) {
        return false;
    }
    const uintptr_t memory = (uintptr_t)scene_pci_region(handle, 2, 4092, 12);
    uint64_t physical, flags;
    if (!memory || !scene_paging_translate(memory, &physical) ||
            physical != f->bars[2].address + 4092 || !scene_paging_query_flags(memory, &flags) ||
            flags != (SCENE_PAGE_WRITABLE | SCENE_PAGE_DEVICE) ||
            (uintptr_t)scene_pci_region(handle, 2, 4096, 4) != memory + 4 ||
            scene_pci_region(handle, 2, 4096, 8192) ||
            !scene_pci_region(handle, 2, size - 1, 1)) {
        return false;
    }
    struct scene_dma_buffer dma = {0};
    if (scene_pci_dma_allocate(handle, 2, 3, &dma) ||
            !scene_pci_dma_allocate(handle, 2, 2, &dma) || dma.size != 8192 || dma.bus % 8192 ||
            !scene_paging_translate((uintptr_t)dma.cpu, &physical) || physical != dma.bus ||
            scene_pci_release(handle)) {
        return false;
    }
    for (size_t i = 0; i < dma.size; ++i) {
        if (((uint8_t *)dma.cpu)[i]) {
            return false;
        }
    }
    struct scene_dma_buffer stale = dma;
    struct scene_dma_buffer bad = dma;
    bad.size--;
    if (scene_pci_dma_free(handle, &bad) || !scene_pci_master(handle, true) ||
            scene_pci_dma_free(handle, &dma) || !scene_pci_master(handle, false) ||
            !scene_pci_dma_free(handle, &dma) || dma.cpu || scene_pci_dma_free(handle, &dma) ||
            !scene_pci_dma_allocate(handle, 2, 2, &dma) || scene_pci_dma_free(handle, &stale) ||
            scene_pci_dma_allocate(handle, 1, 1, &dma) || !scene_pci_dma_free(handle, &dma) ||
            !scene_pci_release(handle) || scene_paging_translate(memory, &physical) ||
            scene_pci_release(handle) || scene_pci_bar_size(handle, 2)) {
        return false;
    }
    const scene_pci_handle again = scene_pci_claim(f);
    if (!again || again == handle || scene_pci_release(handle) || !scene_pci_release(again)) {
        return false;
    }
    for (unsigned i = 0; i < 7; ++i) {
        uint32_t after;
        if (!scene_pci_read32(f, i ? 12U + i * 4U : 4U, &after) || before[i] != after) {
            return false;
        }
    }
    return scene_heap_allocated_bytes() == heap;
}

bool scene_test_pci(const struct scene_boot_info *boot) {
    const uint64_t pages = scene_physical_free_pages();
    const size_t tables = scene_paging_owned_table_count();
    if (!firmware_test() || !pci_test_mcfg(boot) || !layout_test()) {
        return false;
    }
    scene_log_line("ACPI ranges, MCFG, device pages and PCI layouts: verified");
    const struct scene_pci_function *usb = scene_pci_find(0x0c, 3, 0x30, 0);
    const struct scene_pci_function copy = {0};
    uint32_t value = 123;
    if (!usb || !usb->address.bus || !usb->msix || !usb->express ||
            scene_pci_find(0x0c, 3, 0x30, 1) || scene_pci_at(scene_pci_count()) ||
            scene_pci_read32(&copy, 0, &value) || scene_pci_read32(usb, 2, &value) ||
            scene_pci_read32(usb, 4096, &value) || scene_pci_read32(usb, 0, 0) ||
            value != 123 || scene_pci_ecam(usb->address) == boot->pci_ports ||
            scene_pci_read32(usb, 0x100, &value) == boot->pci_ports) {
        return false;
    }
    for (size_t i = 0; i < scene_pci_count(); ++i) {
        const struct scene_pci_function *f = scene_pci_at(i);
        report(f);
        if (f->malformed_caps || f->malformed_bars) {
            return false;
        }
    }
    if (scene_cpu_count() > 1) {
        if (!scene_cpu_run_all(read_ids, 0)) {
            return false;
        }
    } else {
        read_ids(0, 0);
    }
    for (size_t i = 0; i < scene_cpu_count(); ++i) {
        if (!reads[i]) {
            return false;
        }
    }
    bool msix = false;
    if (!resources() || !vectors(usb, &msix) || !scene_test_usb(usb, msix)) {
        scene_log_line("PCI resource test failed");
        return false;
    }
    scene_log_line("PCI exclusive claims, MMIO, DMA and rollback: verified");
    return pages == scene_physical_free_pages() && tables == scene_paging_owned_table_count();
}
