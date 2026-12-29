#include "virtio_pci.h"
#include "../core/thread_internal.h"

#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/physical.h>
#include <scene/thread.h>
#include <scene/virtio_block.h>

#define BLOCK_READ_ONLY (UINT64_C(1) << 5)
#define BLOCK_FLUSH (UINT64_C(1) << 9)
#define IO_TIMEOUT UINT64_C(2000000000)

enum operation { READ = 0, WRITE = 1, FLUSH = 4, GET_ID = 8 };

struct request {
    uint32_t type;
    uint32_t reserved;
    uint64_t sector;
    uint8_t payload[SCENE_BLOCK_SIZE];
    uint8_t status;
};

struct block_dma {
    struct virtio_ring ring;
    struct request request;
};
_Static_assert(sizeof(struct block_dma) <= SCENE_PAGE_SIZE, "Block DMA page");
_Static_assert(offsetof(struct request, payload) == 16, "Virtio block request header");

struct controller {
    struct virtio_pci transport;
    struct virtio_queue queue;
    uint64_t capacity;
    uint8_t generation;
    char serial[20];
    struct scene_block_device *bound;
};
static struct controller disk;

static enum scene_block_result fault(struct controller *d, enum scene_block_result error) {
    /* Quarantine if the device fails to acknowledge reset. Never return
     * memory to the allocator while the device could still be using it. */
    if (!virtio_stop(&d->transport)) {
        scene_log_line("Virtio block reset failed, resources remain pinned");
    }
    return error;
}

static bool ready(void *context) {
    return virtio_ready(context);
}

static enum scene_block_result command(struct controller *d, enum operation type,
        uint64_t lba, void *out, const void *in) {
    struct virtio_pci *v = &d->transport;
    struct virtio_queue *q = &d->queue;
    if (!v->online || !scene_arch_interrupts_enabled() || scene_cpu_current() != 0) {
        return SCENE_BLOCK_ABSENT;
    }
    if (virtio_generation(v) != d->generation) {
        return fault(d, SCENE_BLOCK_IO);
    }
    /* Only the driver-owned DMA page is visible to the controller. */
    struct request *req = &((struct block_dma *)v->dma.cpu)->request;
    const uint64_t address = v->dma.bus + offsetof(struct block_dma, request);
    req->type = (uint32_t)type;
    req->reserved = 0;
    req->sector = lba;
    req->status = 0xff;
    const uint32_t bytes = type == GET_ID ? 20 : type == FLUSH ? 0 : SCENE_BLOCK_SIZE;
    struct virtio_descriptor *chain = q->ring->descriptors;
    chain[0] = (struct virtio_descriptor){address, 16, VIRTIO_DESC_NEXT, 1};
    if (bytes) {
        if (in) {
            memcpy(req->payload, in, bytes);
        } else {
            memset(req->payload, 0, bytes);
        }
        chain[1] = (struct virtio_descriptor){address + 16, bytes,
            VIRTIO_DESC_NEXT | (in ? 0U : VIRTIO_DESC_WRITE), 2};
    }
    chain[bytes ? 2 : 1] = (struct virtio_descriptor){
        address + offsetof(struct request, status), 1, VIRTIO_DESC_WRITE, 0
    };
    const uint64_t start = scene_clock_monotonic_ns();
    if (!virtio_submit(v, q, 0)) {
        return fault(d, SCENE_BLOCK_IO);
    }
    while (!virtio_ready(q)) {
        if (scene_clock_monotonic_ns() - start >= IO_TIMEOUT) {
            return fault(d, SCENE_BLOCK_TIMEOUT);
        }
        if (scene_thread_can_wait()) {
            /* Only a used ring entry completes a command. Recheck after
             * unrelated MSI-X notifications, lost interrupts and cancellation. */
            const uint64_t now = scene_clock_monotonic_ns();
            if (v->msix) {
                const uint64_t until = now + UINT64_C(20000000);
                (void)scene_thread_wait_until(&v->completion, ready, q,
                    until < start + IO_TIMEOUT ? until : start + IO_TIMEOUT);
            } else if (now - start > UINT64_C(200000)) {
                (void)scene_thread_sleep_until(now + UINT64_C(1000000));
            } else {
                scene_arch_cpu_relax();
            }
        } else if (v->msix) {
            /* Close the check/sleep race. Timer interrupts bound the wait
             * even if the device fails to send its completion message. */
            const uint64_t flags = scene_arch_interrupts_save();
            if (!virtio_ready(q)) {
                scene_arch_enable_and_wait();
            } else {
                scene_arch_interrupts_restore(flags);
            }
        } else {
            scene_arch_cpu_relax();
        }
    }
    struct virtio_used used;
    if (!virtio_take(v, q, &used) || used.id || !virtio_healthy(v) ||
            virtio_generation(v) != d->generation || req->status == 0xff ||
            (req->status == 0 && used.size != (out ? bytes : 0U) + 1U)) {
        return fault(d, SCENE_BLOCK_IO);
    }
    if (req->status) {
        return SCENE_BLOCK_IO;
    }
    if (out) {
        memcpy(out, req->payload, bytes);
    }
    return SCENE_BLOCK_OK;
}

static enum scene_block_result read_one(void *ctx, uint64_t sector, uint8_t *out) {
    return command(ctx, READ, sector, out, 0);
}

static enum scene_block_result write_one(void *ctx, uint64_t sector, const uint8_t *in) {
    return command(ctx, WRITE, sector, 0, in);
}

static enum scene_block_result flush(void *ctx) {
    return command(ctx, FLUSH, 0, 0, 0);
}

static bool capacity(struct controller *d) {
    const volatile uint32_t *config = (const volatile uint32_t *)(uintptr_t)d->transport.config;
    for (unsigned i = 0; i < 8; ++i) {
        d->generation = virtio_generation(&d->transport);
        const uint32_t low = config[0];
        const uint32_t high = config[1];
        if (d->generation == virtio_generation(&d->transport)) {
            d->capacity = ((uint64_t)high << 32) | low;
            return d->capacity != 0;
        }
    }
    return false;
}

static bool bind(struct controller *d, const struct scene_pci_function *f) {
    struct virtio_pci *v = &d->transport;
    return virtio_begin(v, f, 0, BLOCK_FLUSH | BLOCK_READ_ONLY, 8, 1) &&
        (v->features & (BLOCK_FLUSH | BLOCK_READ_ONLY)) && capacity(d) &&
        virtio_queue_init(v, &d->queue, 0, 0) && virtio_start(v);
}

static enum scene_block_result probe(const char serial[20], struct scene_block_device *out) {
    if (disk.bound || disk.transport.owner) {
        return SCENE_BLOCK_ABSENT;
    }
    enum scene_block_result last = SCENE_BLOCK_ABSENT;
    for (size_t i = 0; i < scene_pci_count(); ++i) {
        const struct scene_pci_function *f = scene_pci_at(i);
        if (f->vendor != 0x1af4 || f->device != 0x1042 || f->class_code != 1) {
            continue;
        }
        if (bind(&disk, f)) {
            last = command(&disk, GET_ID, 0, disk.serial, 0);
            if (last == SCENE_BLOCK_OK && !memcmp(disk.serial, serial, sizeof(disk.serial))) {
                const bool ro = (disk.transport.features & BLOCK_READ_ONLY) != 0;
                *out = (struct scene_block_device){
                    disk.capacity, &disk, read_one, ro ? 0 : write_one, ro ? 0 : flush
                };
                disk.bound = out;
                scene_log_line(disk.transport.msix ?
                    "Virtio block: MSI-X queue ready" : "Virtio block: polling queue ready");
                scene_log_u64("Virtio block sectors: ", disk.capacity);
                return SCENE_BLOCK_OK;
            }
            if (last == SCENE_BLOCK_OK) {
                last = SCENE_BLOCK_ABSENT;
            }
        } else {
            last = SCENE_BLOCK_IO;
        }
        if (!virtio_stop(&disk.transport)) {
            return SCENE_BLOCK_IO;
        }
    }
    return last;
}

enum scene_block_result scene_virtio_block_probe(const char *serial, struct scene_block_device *out) {
    if (!serial || !serial[0] || !out || !scene_thread_bootstrap() || scene_block_active()) {
        return SCENE_BLOCK_INVALID;
    }
    char wanted[20] = {0};
    size_t n = 0;
    while (n < sizeof(wanted) && serial[n]) {
        wanted[n] = serial[n];
        ++n;
    }
    if (serial[n] || !scene_thread_preempt_disable()) {
        return SCENE_BLOCK_INVALID;
    }
    const enum scene_block_result result = probe(wanted, out);
    (void)scene_thread_preempt_enable();
    return result;
}

uint64_t scene_virtio_block_interrupts(void) {
    return __atomic_load_n(&disk.transport.interrupts, __ATOMIC_RELAXED);
}

bool scene_virtio_block_close(struct scene_block_device *device) {
    if (!device || !scene_thread_bootstrap() || scene_block_active() || disk.bound != device ||
            device->context != &disk || !scene_thread_preempt_disable()) {
        return false;
    }
    const bool ok = virtio_stop(&disk.transport);
    if (ok) {
        disk.bound = 0;
        *device = (struct scene_block_device){0};
    }
    (void)scene_thread_preempt_enable();
    return ok;
}
