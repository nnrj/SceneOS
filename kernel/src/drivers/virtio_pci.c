#include "virtio_pci.h"

#include <scene/clock.h>
#include <scene/physical.h>

/* Modern little-endian PCI transport, VIRTIO 1.2 sections 2.7, 3.1 and 4.1.
 * Use native widths for MMIO. All queue addresses are pairs of 32-bit words. */
struct virtio_common {
    uint32_t device_select, device_feature;
    uint32_t driver_select, driver_feature;
    uint16_t config_vector, queues;
    uint8_t status, generation;
    uint16_t select, size, vector, enable, notify;
    uint32_t descriptors[2], driver[2], device[2];
};

_Static_assert(sizeof(struct virtio_common) == 56 &&
    offsetof(struct virtio_common, select) == 22 &&
    offsetof(struct virtio_common, descriptors) == 32, "Virtio common configuration layout");
_Static_assert(sizeof(struct virtio_descriptor) == 16 && sizeof(struct virtio_used) == 8 &&
    offsetof(struct virtio_ring, available) % 2 == 0 &&
    offsetof(struct virtio_ring, used) % 4 == 0, "Virtio split queue layout");

#define ACKNOWLEDGE 1U
#define DRIVER 2U
#define DRIVER_OK 4U
#define FEATURES_OK 8U
#define NO_VECTOR UINT16_MAX

enum { COMMON = 1, NOTIFY, ISR, CONFIG };
struct capability {
    unsigned bar;
    uint32_t offset, size;
};

static bool discover(struct virtio_pci *v, const struct scene_pci_function *f, size_t config_bytes) {
    struct capability caps[5] = {0};
    uint32_t word;
    if (!(f->status & 16U) || !scene_pci_read32(f, 0x34, &word)) {
        return false;
    }
    unsigned offset = word & 255U;
    uint64_t visited = 0;
    while (offset) {
        const uint64_t bit = UINT64_C(1) << (offset / 4U);
        if ((offset & 3U) || offset < 0x40U || (visited & bit) ||
                !scene_pci_read32(f, offset, &word)) {
            return false;
        }
        visited |= bit;
        const unsigned id = word & 255U, type = word >> 24, length = (word >> 16) & 255U;
        const unsigned next = (word >> 8) & 255U;
        if (id == 9 && type >= COMMON && type <= CONFIG && !caps[type].size) {
            uint32_t bar, base, size;
            if (length < (type == NOTIFY ? 20U : 16U) || offset + length > 256U ||
                    !scene_pci_read32(f, offset + 4U, &bar) ||
                    !scene_pci_read32(f, offset + 8U, &base) ||
                    !scene_pci_read32(f, offset + 12U, &size)) {
                return false;
            }
            bar &= 255U;
            const unsigned align = type == COMMON ? 4U : type == NOTIFY ? 2U : type == ISR ? 1U : 4U;
            if (bar < 6 && scene_pci_bar_size(v->owner, bar)) {
                if (!size || (base % align) || (uint64_t)base + size > scene_pci_bar_size(v->owner, bar)) {
                    return false;
                }
                for (unsigned i = 1; i <= CONFIG; ++i) {
                    if (caps[i].size && caps[i].bar == bar &&
                            base < (uint64_t)caps[i].offset + caps[i].size &&
                            caps[i].offset < (uint64_t)base + size) {
                        return false;
                    }
                }
                if (type == NOTIFY && (!scene_pci_read32(f, offset + 16U, &v->multiplier) ||
                        v->multiplier == 1 || (v->multiplier & (v->multiplier - 1U)))) {
                    return false;
                }
                caps[type] = (struct capability){bar, base, size};
            }
        }
        offset = next;
    }
    if (caps[COMMON].size < sizeof(struct virtio_common) || caps[ISR].size < 1 ||
            caps[NOTIFY].size < 2 || caps[CONFIG].size < config_bytes) {
        return false;
    }
    v->notify_offset = caps[NOTIFY].offset;
    v->notify_bar = caps[NOTIFY].bar;
    v->notify_size = caps[NOTIFY].size;
    v->isr = scene_pci_region(v->owner, caps[ISR].bar, caps[ISR].offset, 1);
    if (config_bytes) {
        v->config = scene_pci_region(v->owner, caps[CONFIG].bar, caps[CONFIG].offset, config_bytes);
    }
    if (!v->isr || (config_bytes && !v->config)) {
        return false;
    }
    v->common = scene_pci_region(v->owner, caps[COMMON].bar, caps[COMMON].offset, sizeof(*v->common));
    return v->common != 0;
}

static bool reset(volatile struct virtio_common *common) {
    const uint64_t start = scene_clock_monotonic_ns();
    common->status = 0;
    while (common->status != 0) {
        if (scene_clock_monotonic_ns() - start > UINT64_C(1000000000)) {
            return false;
        }
        scene_arch_cpu_relax();
    }
    return true;
}

static void interrupt(void *context) {
    struct virtio_pci *v = context;
    __atomic_fetch_add(&v->interrupts, 1, __ATOMIC_RELAXED);
    (void)scene_wait_queue_wake_all(&v->completion);
}

static bool negotiate(struct virtio_pci *v, uint64_t required, uint64_t optional) {
    volatile struct virtio_common *c = v->common;
    c->status = ACKNOWLEDGE;
    c->status = ACKNOWLEDGE | DRIVER;
    c->device_select = 0;
    uint64_t offered = c->device_feature;
    c->device_select = 1;
    offered |= (uint64_t)c->device_feature << 32;
    required |= VIRTIO_VERSION_1;
    /* No IOMMU mappings are installed by the direct-DMA transport. */
    if ((offered & (UINT64_C(1) << 33)) || (offered & required) != required) {
        return false;
    }
    v->features = offered & (required | optional);
    c->driver_select = 0;
    c->driver_feature = (uint32_t)v->features;
    c->driver_select = 1;
    c->driver_feature = (uint32_t)(v->features >> 32);
    c->status = ACKNOWLEDGE | DRIVER | FEATURES_OK;
    return c->status == (ACKNOWLEDGE | DRIVER | FEATURES_OK);
}

static bool configuration_vector(struct virtio_pci *v) {
    if (!v->msix) {
        return true;
    }
    v->common->config_vector = 0;
    return v->common->config_vector == 0;
}

bool virtio_begin(struct virtio_pci *v, const struct scene_pci_function *f,
        uint64_t required, uint64_t optional, size_t config_bytes, size_t dma_pages) {
    if (!v || !f || v->owner || f->vendor != 0x1af4 || !scene_clock_ready()) {
        return false;
    }
    *v = (struct virtio_pci){.owner = scene_pci_claim(f)};
    if (!v->owner || !discover(v, f, config_bytes) || !reset(v->common) ||
            !negotiate(v, required, optional) ||
            !scene_pci_dma_allocate(v->owner, dma_pages, 1, &v->dma)) {
        return false;
    }
    v->msix = scene_pci_msix_attach(v->owner, interrupt, v);
    return configuration_vector(v);
}

bool virtio_restart(struct virtio_pci *v) {
    if (!v || !v->owner || !v->online || !v->master || !v->common || !v->dma.cpu) {
        return false;
    }
    v->online = false;
    if (!reset(v->common) || !scene_pci_master(v->owner, false)) {
        return false;
    }
    v->master = false;
    return negotiate(v, v->features, 0) && configuration_vector(v);
}

static void write_address(volatile uint32_t *pair, uint64_t address) {
    pair[0] = (uint32_t)address;
    pair[1] = (uint32_t)(address >> 32);
}

bool virtio_queue_init(struct virtio_pci *v, struct virtio_queue *q, uint16_t index,
        size_t dma_offset) {
    volatile struct virtio_common *c = v->common;
    if (!c || !q || index >= c->queues || dma_offset % 16 || dma_offset > v->dma.size ||
            sizeof(struct virtio_ring) > v->dma.size - dma_offset || v->online) {
        return false;
    }
    c->select = index;
    const uint16_t maximum = c->size;
    if (c->enable || maximum < 4 || (maximum & (maximum - 1U))) {
        return false;
    }
    const uint64_t offset = (uint64_t)c->notify * v->multiplier;
    if (offset + 2 > v->notify_size) {
        return false;
    }
    *q = (struct virtio_queue){
        .ring = (void *)((uint8_t *)v->dma.cpu + dma_offset), .index = index,
        .count = maximum < VIRTIO_QUEUE_MAX ? maximum : VIRTIO_QUEUE_MAX,
        .notify = scene_pci_region(v->owner, v->notify_bar, v->notify_offset + offset, 2)
    };
    if (!q->notify) {
        return false;
    }
    c->size = q->count;
    c->vector = v->msix ? 0 : NO_VECTOR;
    if (c->size != q->count || (v->msix && c->vector != 0)) {
        return false;
    }
    const uint64_t base = v->dma.bus + dma_offset;
    write_address(c->descriptors, base);
    write_address(c->driver, base + offsetof(struct virtio_ring, available));
    write_address(c->device, base + offsetof(struct virtio_ring, used));
    q->ring->available.flags = v->msix ? 0 : 1;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    c->enable = 1;
    return c->enable == 1;
}

bool virtio_start(struct virtio_pci *v) {
    if (!scene_pci_master(v->owner, true)) {
        return false;
    }
    v->master = true;
    v->common->status = ACKNOWLEDGE | DRIVER | FEATURES_OK | DRIVER_OK;
    v->online = true;
    return virtio_healthy(v);
}

bool virtio_healthy(const struct virtio_pci *v) {
    return v->online && v->common->status == (ACKNOWLEDGE | DRIVER | FEATURES_OK | DRIVER_OK);
}

uint8_t virtio_generation(const struct virtio_pci *v) {
    return v->common->generation;
}

bool virtio_submit(struct virtio_pci *v, struct virtio_queue *q, uint16_t first) {
    if (!virtio_healthy(v) || !q->count || first >= q->count ||
            (uint16_t)(q->submitted - q->consumed) >= q->count) {
        return false;
    }
    struct virtio_ring *ring = q->ring;
    ring->available.entries[q->submitted % q->count] = first;
    ++q->submitted;
    __atomic_store_n(&ring->available.index, q->submitted, __ATOMIC_RELEASE);
    /* Order writes to the coherent ring before the uncached doorbell. */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    *q->notify = q->index;
    return true;
}

bool virtio_ready(const struct virtio_queue *q) {
    return __atomic_load_n(&q->ring->used.index, __ATOMIC_ACQUIRE) != q->consumed;
}

bool virtio_take(struct virtio_pci *v, struct virtio_queue *q, struct virtio_used *used) {
    const uint16_t next = __atomic_load_n(&q->ring->used.index, __ATOMIC_ACQUIRE);
    if (!q->count || next == q->consumed ||
            (uint16_t)(next - q->consumed) > (uint16_t)(q->submitted - q->consumed)) {
        return false;
    }
    *used = q->ring->used.entries[q->consumed % q->count];
    ++q->consumed;
    if (!v->msix) {
        (void)*v->isr;
    }
    return used->id < q->count;
}

bool virtio_stop(struct virtio_pci *v) {
    if (!v->owner) {
        return true;
    }
    v->online = false;
    const bool stopped = !v->common || reset(v->common);
    if (v->master && !scene_pci_master(v->owner, false)) {
        return false;
    }
    v->master = false;
    if (!stopped || (v->msix && !scene_pci_msix_detach(v->owner))) {
        return false;
    }
    v->msix = false;
    if ((v->dma.cpu && !scene_pci_dma_free(v->owner, &v->dma)) || !scene_pci_release(v->owner)) {
        return false;
    }
    *v = (struct virtio_pci){0};
    return true;
}
