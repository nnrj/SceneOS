#ifndef SCENE_PCI_H
#define SCENE_PCI_H

#include <scene/boot.h>

struct scene_pci_address {
    uint16_t segment;
    uint8_t bus, slot, function;
};

enum scene_pci_bar_kind {
    SCENE_PCI_UNUSED,
    SCENE_PCI_IO,
    SCENE_PCI_MEMORY32,
    SCENE_PCI_MEMORY64,
    SCENE_PCI_MEMORY_LOW
};

struct scene_pci_bar {
    uint64_t address;
    enum scene_pci_bar_kind kind;
    bool prefetch;
};

/* Read-only firmware assignments at boot. A zero address does not prove
 * that the BAR is unimplemented. Enumeration never probes sizes by writing. */
struct scene_pci_function {
    struct scene_pci_address address;
    uint16_t vendor, device, command, status;
    uint8_t class_code, subclass, interface, revision;
    uint8_t header, interrupt_line, interrupt_pin;
    uint8_t primary, secondary, subordinate;
    uint8_t msi, msix, express;
    bool malformed_caps, malformed_bars;
    struct scene_pci_bar bars[6];
};

bool scene_pci_init(const struct scene_boot_info *boot);
size_t scene_pci_count(void);
const struct scene_pci_function *scene_pci_at(size_t index);
const struct scene_pci_function *scene_pci_find(uint8_t class_code, uint8_t subclass,
    uint8_t interface, size_t index);
/* Aligned config accesses from kernel work only, never from IRQs. */
bool scene_pci_read32(const struct scene_pci_function *function, unsigned offset, uint32_t *value);
bool scene_pci_ecam(struct scene_pci_address address);

#endif
