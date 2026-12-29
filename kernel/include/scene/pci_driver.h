#ifndef SCENE_PCI_DRIVER_H
#define SCENE_PCI_DRIVER_H

#include <scene/arch.h>
#include <scene/pci.h>

/* Exclusive kernel ownership of a quiescent, firmware-assigned endpoint.
 * BSP work only, with interrupts enabled. Zero handles are invalid. Drivers
 * must stop the device and join all users before releasing any resource. */
typedef uint64_t scene_pci_handle;
scene_pci_handle scene_pci_claim(const struct scene_pci_function *function);
uint64_t scene_pci_bar_size(scene_pci_handle handle, unsigned index);
volatile void *scene_pci_region(scene_pci_handle handle, unsigned index,
    uint64_t offset, size_t length);
bool scene_pci_release(scene_pci_handle handle);

/* One MSI-X vector (table entry zero). Attach and detach with bus mastering off. */
bool scene_pci_msix_attach(scene_pci_handle handle, scene_message_handler handler, void *context);
bool scene_pci_msix_detach(scene_pci_handle handle);
/* Conventional MSI, one vector. Mutually exclusive with MSI-X. */
bool scene_pci_msi_attach(scene_pci_handle handle, scene_message_handler handler, void *context);
bool scene_pci_msi_detach(scene_pci_handle handle);

struct scene_dma_buffer {
    void *cpu;
    uint64_t bus;
    size_t size;
    uint64_t cookie;
};

/* Pass a zero-initialized record. Keep the exact record until release. */
bool scene_pci_dma_allocate(scene_pci_handle handle, size_t pages, size_t alignment_pages,
    struct scene_dma_buffer *buffer);
bool scene_pci_master(scene_pci_handle handle, bool enable);
/* Only after device reset and bus master disable. */
bool scene_pci_dma_free(scene_pci_handle handle, struct scene_dma_buffer *buffer);

#endif
