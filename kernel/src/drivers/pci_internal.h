#ifndef SCENE_PCI_INTERNAL_H
#define SCENE_PCI_INTERNAL_H

#include <scene/pci.h>

struct pci_window {
    uint64_t base;
    uint16_t segment;
    uint8_t first, last;
};

struct pci_view {
    struct scene_pci_address address;
    const volatile uint32_t *page;
    bool writable;
};

bool pci_windows_init(const struct scene_boot_info *boot);
size_t pci_window_count(void);
struct pci_window pci_window_at(size_t n);
bool pci_open(struct pci_view *view, struct scene_pci_address address);
bool pci_known(const struct scene_pci_function *function);
extern const struct scene_boot_info *pci_boot;
bool pci_edit(struct pci_view *view, struct scene_pci_address address);
void pci_set16(struct pci_view *view, unsigned offset, uint16_t value);
void pci_set_bar(struct pci_view *view, unsigned index, uint32_t value);
bool pci_mmio_span(const struct scene_boot_info *boot, uint64_t base, uint64_t size);
void pci_close(struct pci_view *view);
uint32_t pci_get(const struct pci_view *view, unsigned offset);
bool pci_decode_bars(const uint32_t *values, unsigned count, struct scene_pci_bar bars[6]);
void pci_capabilities(const struct pci_view *view, struct scene_pci_function *f);
#if defined(SCENEOS_PCI_SELF_TEST)
bool pci_test_mcfg(const struct scene_boot_info *boot);
#endif

#endif
