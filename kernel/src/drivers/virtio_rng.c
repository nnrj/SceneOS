#include "virtio_pci.h"
#include <scene/entropy.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/physical.h>
#include "../core/thread_internal.h"

/* Virtio 1.2 section 5.4. One device-writable buffer. Do not resubmit it
 * until the last returned byte has been consumed. Short completions are legal. */
struct source {
    struct virtio_ring ring;
    uint8_t bytes[SCENE_RANDOM_MAX];
};
_Static_assert(sizeof(struct source) <= SCENE_PAGE_SIZE, "entropy buffer size");

static struct virtio_pci device;
static struct virtio_queue queue;
static unsigned cursor, available;
static bool failed;

bool scene_entropy_stop(void) {
    if (!scene_thread_bootstrap() || !virtio_stop(&device)) {
        return false;
    }
    cursor = available = 0;
    failed = false;
    return true;
}

bool scene_entropy_start(void) {
    if (!scene_thread_bootstrap() || device.owner) {
        return false;
    }
    for (size_t i = 0; i < scene_pci_count(); ++i) {
        const struct scene_pci_function *f = scene_pci_at(i);
        if (f->vendor != 0x1af4 || f->device != 0x1044) {
            continue;
        }
        if (virtio_begin(&device, f, 0, 0, 0, 1) && virtio_queue_init(&device, &queue, 0, 0) &&
            virtio_start(&device)) {
            queue.ring->descriptors[0] = (struct virtio_descriptor){
                device.dma.bus + offsetof(struct source, bytes), SCENE_RANDOM_MAX, VIRTIO_DESC_WRITE, 0
            };
            if (virtio_submit(&device, &queue, 0)) {
                scene_log_line(device.msix ? "virtio-rng: MSI-X ready" : "virtio-rng: polling ready");
                return true;
            }
        }
        (void)scene_entropy_stop();
        scene_log_line("virtio-rng unavailable");
        return false;
    }
    return false;
}

static int consume(uintptr_t address, unsigned size) {
    if (!device.online) {
        return -SCENE_ENODEV;
    }
    if (failed || !virtio_healthy(&device)) {
        return -SCENE_EIO;
    }
    if (!available) {
        if (!virtio_ready(&queue)) {
            return -SCENE_EAGAIN;
        }
        struct virtio_used used;
        if (!virtio_take(&device, &queue, &used) || used.id || !used.size ||
            used.size > SCENE_RANDOM_MAX) {
            return -SCENE_EIO;
        }
        cursor = 0;
        available = used.size;
    }
    uint8_t *bytes = ((struct source *)device.dma.cpu)->bytes + cursor;
    const unsigned n = available < size ? available : size;
    if (!scene_space_write(scene_space_current(), address, bytes, n)) {
        return -SCENE_EFAULT;
    }
    memset(bytes, 0, n);
    cursor += n;
    available -= n;
    if (!available && !virtio_submit(&device, &queue, 0)) {
        failed = true;
    }
    return (int)n;
}

int64_t scene_entropy_read(uintptr_t address, uint64_t size) {
    /* All callers run this bounded, nonblocking part on the BSP. */
    if (!size || size > SCENE_RANDOM_MAX || !scene_thread_preempt_disable()) {
        return -SCENE_EINVAL;
    }
    const int result = consume(address, (unsigned)size);
    if (result == -SCENE_EIO) {
        failed = true;
    }
    (void)scene_thread_preempt_enable();
    return result;
}
