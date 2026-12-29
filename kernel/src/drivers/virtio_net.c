#include "ethernet.h"
#include "virtio_pci.h"

#include <scene/log.h>
#include <scene/memory.h>
#include <scene/physical.h>

/* VIRTIO 1.2 section 5.1. One queue pair, no offloads, no mergeable
 * buffers. The modern 12-byte header includes num_buffers in both directions. */
#define MAC (UINT64_C(1) << 5)
#define STATUS (UINT64_C(1) << 16)

struct packet {
    uint8_t flags, gso;
    uint16_t header, segment, checksum_start, checksum_offset, buffers;
    uint8_t bytes[SCENE_FRAME_MAX];
};

struct network_dma {
    _Alignas(16) struct virtio_ring receive, transmit;
    struct packet input[VIRTIO_QUEUE_MAX], output[VIRTIO_QUEUE_MAX];
};
_Static_assert(offsetof(struct packet, bytes) == 12 && VIRTIO_QUEUE_MAX <= 32, "virtio-net buffers");

static struct virtio_pci pci;
static struct virtio_queue rx, tx;
static uint32_t busy;

static bool link(void) {
    if (!virtio_healthy(&pci)) {
        return false;
    }
    return !(pci.features & STATUS) || (pci.config[6] & 1U);
}

static uint64_t interrupts(void) {
    return __atomic_load_n(&pci.interrupts, __ATOMIC_RELAXED);
}

static bool start(const struct scene_pci_function *f, uint8_t mac[6]) {
    if (f->vendor != 0x1af4 || f->device != 0x1041 ||
        !virtio_begin(&pci, f, MAC, STATUS, 8,
                      (sizeof(struct network_dma) + SCENE_PAGE_SIZE - 1) / SCENE_PAGE_SIZE) ||
        !virtio_queue_init(&pci, &rx, 0, offsetof(struct network_dma, receive)) ||
        !virtio_queue_init(&pci, &tx, 1, offsetof(struct network_dma, transmit))) {
        return false;
    }
    const uint8_t generation = virtio_generation(&pci);
    for (unsigned i = 0; i < 6; ++i) {
        mac[i] = pci.config[i];
    }
    if (generation != virtio_generation(&pci) || !virtio_start(&pci)) {
        return false;
    }
    busy = 0;
    for (uint16_t i = 0; i < rx.count; ++i) {
        rx.ring->descriptors[i] = (struct virtio_descriptor){
            pci.dma.bus + offsetof(struct network_dma, input) + i * sizeof(struct packet),
            sizeof(struct packet), VIRTIO_DESC_WRITE, 0
        };
        if (!virtio_submit(&pci, &rx, i)) {
            return false;
        }
    }
    scene_log_line(pci.msix ? "virtio-net: MSI-X ready" : "virtio-net: polling ready");
    return true;
}

static bool stop(void) {
    return virtio_stop(&pci);
}

static int receive(uint8_t *bytes) {
    if (!virtio_healthy(&pci)) {
        return -SCENE_EIO;
    }
    if (!virtio_ready(&rx)) {
        return 0;
    }
    struct virtio_used used;
    if (!virtio_take(&pci, &rx, &used) || used.size > sizeof(struct packet)) {
        return -SCENE_EIO;
    }
    const struct packet *p = &((struct network_dma *)pci.dma.cpu)->input[used.id];
    const unsigned header = offsetof(struct packet, bytes);
    int result = -SCENE_EAGAIN;
    /* Without MRG_RXBUF every used entry is exactly one packet. Some
     * QEMU backends leave num_buffers zero instead of writing one. */
    if (used.size >= header + 14 && !p->flags && !p->gso && p->buffers <= 1) {
        result = (int)(used.size - header);
        memcpy(bytes, p->bytes, (size_t)result);
    }
    return virtio_submit(&pci, &rx, (uint16_t)used.id) ? result : -SCENE_EIO;
}

static int transmit(const uint8_t *bytes, unsigned size) {
    if (!virtio_healthy(&pci)) {
        return -SCENE_EIO;
    }
    while (virtio_ready(&tx)) {
        struct virtio_used used;
        if (!virtio_take(&pci, &tx, &used) || used.size || !(busy & (1U << used.id))) {
            return -SCENE_EIO;
        }
        busy &= ~(1U << used.id);
    }
    uint16_t id = 0;
    while (id < tx.count && (busy & (1U << id))) {
        ++id;
    }
    if (id == tx.count) {
        return -SCENE_EAGAIN;
    }
    struct packet *p = &((struct network_dma *)pci.dma.cpu)->output[id];
    memset(p, 0, offsetof(struct packet, bytes));
    memcpy(p->bytes, bytes, size);
    tx.ring->descriptors[id] = (struct virtio_descriptor){
        pci.dma.bus + offsetof(struct network_dma, output) + id * sizeof(*p),
        (uint32_t)offsetof(struct packet, bytes) + size, 0, 0
    };
    busy |= 1U << id;
    return virtio_submit(&pci, &tx, id) ? (int)size : -SCENE_EIO;
}

const struct ethernet virtio_net = {start, stop, link, receive, transmit, interrupts};
