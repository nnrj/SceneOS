#ifndef SCENE_XHCI_H
#define SCENE_XHCI_H

#include <scene/pci_driver.h>
#include <scene/thread.h>

/* One BSP thread owns the command, event and transfer rings. Coherent
 * little-endian DMA, one interrupt IN and one control pipe per root device. */
#define XHCI_SLOTS 8U
#define XHCI_PORTS 64U
#define USB_DESCRIPTOR_LIMIT 1024U

struct trb {
    uint64_t parameter;
    uint32_t status, control;
};

struct xhci_ring {
    struct trb *trbs;
    uint64_t bus;
    unsigned index, cycle;
};

struct xhci_device {
    unsigned slot, port, speed, endpoint, packet;
    struct xhci_ring control, in;
    uint64_t pending;
    bool live, failed;
};

struct xhci {
    scene_pci_handle owner;
    volatile uint32_t *op, *interrupter, *doorbell;
    struct scene_dma_buffer dma, scratch;
    unsigned slots, ports, stride;
    uint8_t usb2[XHCI_PORTS + 1];
    uint8_t slot_type[XHCI_PORTS + 1];
    struct xhci_device devices[XHCI_SLOTS + 1];
    struct xhci_ring command, events;
    struct scene_wait_queue wake;
    uint64_t interrupts;
    bool msix, master, failed, changed;
};

bool xhci_start(struct xhci *h, const struct scene_pci_function *pci);
bool xhci_stop(struct xhci *h);
bool xhci_connected(struct xhci *h, unsigned port, bool *changed);
struct xhci_device *xhci_address(struct xhci *h, unsigned port);
bool xhci_disable(struct xhci *h, struct xhci_device *d);
bool xhci_packet(struct xhci *h, struct xhci_device *d, unsigned size);
bool xhci_configure(struct xhci *h, struct xhci_device *d,
    unsigned endpoint, unsigned packet, unsigned interval);
bool xhci_control(struct xhci *h, struct xhci_device *d, uint8_t type, uint8_t request,
    uint16_t value, uint16_t index, uint8_t *data, uint16_t length);
void xhci_interrupt_in(struct xhci *h, struct xhci_device *d);
void xhci_poll(struct xhci *h, uint64_t until);
void usb_report(struct xhci_device *d, const uint8_t *data, size_t length);

#endif
