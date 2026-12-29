#ifndef SCENE_VIRTIO_PCI_H
#define SCENE_VIRTIO_PCI_H

#include <scene/pci_driver.h>
#include <scene/thread.h>

#define VIRTIO_VERSION_1 (UINT64_C(1) << 32)
#define VIRTIO_DESC_NEXT 1U
#define VIRTIO_DESC_WRITE 2U
#define VIRTIO_QUEUE_MAX 32U

struct virtio_descriptor {
    uint64_t address;
    uint32_t size;
    uint16_t flags;
    uint16_t next;
};

struct virtio_used {
    uint32_t id;
    uint32_t size;
};

struct virtio_ring {
    struct virtio_descriptor descriptors[VIRTIO_QUEUE_MAX];
    struct {
        uint16_t flags, index;
        uint16_t entries[VIRTIO_QUEUE_MAX];
        uint16_t event;
    } available;
    _Alignas(4) struct {
        uint16_t flags, index;
        struct virtio_used entries[VIRTIO_QUEUE_MAX];
        uint16_t event;
    } used;
};

struct virtio_queue {
    struct virtio_ring *ring;
    volatile uint16_t *notify;
    uint16_t index, count, submitted, consumed;
};

struct virtio_common;
struct virtio_pci {
    scene_pci_handle owner;
    struct scene_dma_buffer dma;
    volatile struct virtio_common *common;
    volatile uint8_t *config;
    volatile uint8_t *isr;
    uint64_t features;
    unsigned notify_bar;
    uint32_t notify_offset, notify_size, multiplier;
    uint64_t interrupts;
    struct scene_wait_queue completion;
    bool msix, master, online;
};

bool virtio_begin(struct virtio_pci *v, const struct scene_pci_function *f,
    uint64_t required, uint64_t optional, size_t config_bytes, size_t dma_pages);
/* A single client must quiesce all producers and waiters first. Keep the
 * allocation and vector, renegotiate the same features and rebuild queues
 * with virtio_queue_init before starting. Stop the device on any failure. */
bool virtio_restart(struct virtio_pci *v);
bool virtio_queue_init(struct virtio_pci *v, struct virtio_queue *q, uint16_t index,
    size_t dma_offset);
bool virtio_start(struct virtio_pci *v);
bool virtio_submit(struct virtio_pci *v, struct virtio_queue *q, uint16_t first);
bool virtio_take(struct virtio_pci *v, struct virtio_queue *q, struct virtio_used *used);
bool virtio_ready(const struct virtio_queue *q);
bool virtio_healthy(const struct virtio_pci *v);
uint8_t virtio_generation(const struct virtio_pci *v);
/* A failed reset leaves the object and its DMA memory pinned. */
bool virtio_stop(struct virtio_pci *v);

#endif
