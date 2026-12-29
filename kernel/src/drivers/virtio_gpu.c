#include "virtio_pci.h"
#include "../core/thread_internal.h"

#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/virtio_gpu.h>

/* VIRTIO 1.2 section 5.7. One non-VGA scanout, one resource, no 3D
 * features. All DMA addresses refer to the dedicated kernel allocation. */
#define TIMEOUT_NS UINT64_C(2000000000)
#define SURFACE 1U
#define BGRX 2U
#define FENCE 1U
#define DISPLAY_EVENT 1U
#define MAX_OUTPUTS 16U
#define MAX_WIDTH 1280U
#define MAX_HEIGHT 800U
#define PIXEL_BYTES (MAX_WIDTH * MAX_HEIGHT * 4U)

enum {
    DISPLAY_INFO = 0x100, CREATE = 0x101, SCANOUT = 0x103, FLUSH = 0x104,
    TRANSFER = 0x105, ATTACH = 0x106, OK = 0x1100, OUTPUTS = 0x1101
};

struct header {
    uint32_t type, flags;
    uint64_t fence;
    uint32_t context, reserved;
};

struct rect {
    uint32_t x, y, width, height;
};

struct output {
    struct rect rect;
    uint32_t enabled, flags;
};

struct request {
    struct header header;
    union {
        struct { uint32_t id, format, width, height; } create;
        struct { uint32_t id, entries; uint64_t bus; uint32_t bytes, padding; } attach;
        struct { struct rect rect; uint32_t index, id; } scanout;
        struct { struct rect rect; uint64_t offset; uint32_t id, padding; } transfer;
        struct { struct rect rect; uint32_t id, padding; } flush;
    };
};

struct reply {
    struct header header;
    struct output display[MAX_OUTPUTS];
};

struct control {
    _Alignas(16) struct virtio_ring commands, cursor;
    struct request request;
    struct reply response;
};

_Static_assert(sizeof(struct header) == 24 && sizeof(struct rect) == 16 &&
    sizeof(struct reply) == 408 && sizeof(struct request) == 56 &&
    offsetof(struct request, attach.bus) == 32 && offsetof(struct request, transfer.offset) == 40,
    "virtio-gpu command layout");
_Static_assert(sizeof(struct control) <= SCENE_PAGE_SIZE, "virtio-gpu control page");

static struct virtio_pci pci;
static struct virtio_queue controlq, cursorq;
static struct scene_framebuffer fb;
static uint64_t sequence;
static bool frame_sent, partial_sent;

static bool ready(void *context) {
    return virtio_ready(context);
}

/* Exactly one command in flight. Fence even the transfer, since neither
 * its backing store nor the request page may be reused early. */
static bool submit(struct request *req, uint32_t length) {
    if (!virtio_healthy(&pci) || !scene_arch_interrupts_enabled() ||
        scene_cpu_current() || sequence == UINT64_MAX) {
        return false;
    }
    struct control *page = pci.dma.cpu;
    const uint32_t expected = req->header.type == DISPLAY_INFO ? OUTPUTS : OK;
    const uint32_t bytes = expected == OUTPUTS ? sizeof(struct reply) : sizeof(struct header);
    req->header.flags = FENCE;
    req->header.fence = ++sequence;
    memcpy(&page->request, req, length);
    memset(&page->response, 0, bytes);
    struct virtio_descriptor *descs = controlq.ring->descriptors;
    descs[0] = (struct virtio_descriptor){
        pci.dma.bus + offsetof(struct control, request), length, VIRTIO_DESC_NEXT, 1
    };
    descs[1] = (struct virtio_descriptor){
        pci.dma.bus + offsetof(struct control, response), bytes, VIRTIO_DESC_WRITE, 0
    };
    const uint64_t start = scene_clock_monotonic_ns();
    if (!virtio_submit(&pci, &controlq, 0)) {
        return false;
    }
    while (!virtio_ready(&controlq)) {
        const uint64_t now = scene_clock_monotonic_ns();
        if (now - start >= TIMEOUT_NS || !virtio_healthy(&pci)) {
            scene_log_u64("virtio-gpu: command timeout ", req->header.type);
            return false;
        }
        if (pci.msix && scene_thread_can_wait()) {
            (void)scene_thread_wait_until(&pci.completion, ready, &controlq, now + UINT64_C(20000000));
        } else if (!pci.msix && now - start > UINT64_C(200000) && scene_thread_can_wait()) {
            (void)scene_thread_sleep_until(now + UINT64_C(1000000));
        } else {
            scene_arch_cpu_relax();
        }
    }
    struct virtio_used used;
    if (!virtio_take(&pci, &controlq, &used) || used.id || used.size != bytes ||
        !virtio_healthy(&pci)) {
        scene_log_u64("virtio-gpu: invalid completion for ", req->header.type);
        return false;
    }
    const struct header h = page->response.header;
    if (h.type != expected || h.flags != FENCE || h.fence != sequence || h.context || h.reserved) {
        scene_log_u64("virtio-gpu: rejected response ", h.type);
        return false;
    }
    return true;
}

static bool display_info(struct rect *mode) {
    volatile uint32_t *config = (volatile uint32_t *)pci.config;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        if (config[0] & DISPLAY_EVENT) {
            config[1] = DISPLAY_EVENT;
        }
        const uint8_t generation = virtio_generation(&pci);
        const uint32_t count = config[2];
        struct request query = {.header.type = DISPLAY_INFO};
        if (count == 0 || count > MAX_OUTPUTS || !submit(&query, sizeof(struct header))) {
            return false;
        }
        if (generation != virtio_generation(&pci) || (config[0] & DISPLAY_EVENT)) {
            continue;
        }
        const struct control *page = pci.dma.cpu;
        const struct output first = page->response.display[0];
        if (mode) {
            /* Retain a fixed desktop size after startup. A later host window
             * resize is a preferred mode notification, not an ABI resize. */
            *mode = (struct rect){0, 0, 1024, 768};
            if (first.enabled && first.rect.width >= 640 && first.rect.width <= MAX_WIDTH &&
                first.rect.height >= 480 && first.rect.height <= MAX_HEIGHT) {
                mode->width = first.rect.width;
                mode->height = first.rect.height;
            }
        }
        return true;
    }
    return false;
}

static bool update(struct rect rect) {
    struct request transfer = {.header.type = TRANSFER, .transfer = {
        .rect = rect, .offset = rect.y * fb.pitch + rect.x * 4U, .id = SURFACE
    }};
    struct request flush = {.header.type = FLUSH, .flush = {.rect = rect, .id = SURFACE}};
    return submit(&transfer, sizeof(struct header) + sizeof(transfer.transfer)) &&
        submit(&flush, sizeof(struct header) + sizeof(flush.flush));
}

static bool configure(bool restore) {
    /* Only the first page holds queues and messages. The rest contains
     * the desktop, including unchanged regions of the last submission. */
    memset(pci.dma.cpu, 0, SCENE_PAGE_SIZE);
    if (!virtio_queue_init(&pci, &controlq, 0, offsetof(struct control, commands)) ||
        !virtio_queue_init(&pci, &cursorq, 1, offsetof(struct control, cursor)) ||
        !virtio_start(&pci)) {
        return false;
    }
    struct rect mode = {0, 0, (uint32_t)fb.width, (uint32_t)fb.height};
    if (!display_info(restore ? 0 : &mode)) {
        return false;
    }
    const uint32_t bytes = mode.width * mode.height * 4U;
    struct request create = {.header.type = CREATE, .create = {SURFACE, BGRX, mode.width, mode.height}};
    struct request attach = {.header.type = ATTACH, .attach = {
        .id = SURFACE, .entries = 1, .bus = pci.dma.bus + SCENE_PAGE_SIZE, .bytes = bytes
    }};
    struct request output = {.header.type = SCANOUT, .scanout = {mode, 0, SURFACE}};
    if (!submit(&create, sizeof(struct header) + sizeof(create.create)) ||
        !submit(&attach, sizeof(struct header) + sizeof(attach.attach)) ||
        !submit(&output, sizeof(struct header) + sizeof(output.scanout))) {
        return false;
    }
    fb = (struct scene_framebuffer){
        .address = (uint8_t *)pci.dma.cpu + SCENE_PAGE_SIZE,
        .width = mode.width, .height = mode.height, .pitch = mode.width * 4U,
        .bits_per_pixel = 32, .red_mask_size = 8, .red_mask_shift = 16,
        .green_mask_size = 8, .green_mask_shift = 8, .blue_mask_size = 8
    };
    return update(mode);
}

void scene_virtio_gpu_stop(void) {
    fb = (struct scene_framebuffer){0};
    if (!virtio_stop(&pci)) {
        scene_log_line("virtio-gpu: reset failed, resources remain pinned");
    }
}

const struct scene_framebuffer *scene_virtio_gpu_start(void) {
    if (!scene_thread_bootstrap() || pci.owner) {
        return 0;
    }
    for (size_t i = 0; i < scene_pci_count(); ++i) {
        const struct scene_pci_function *f = scene_pci_at(i);
        if (f->vendor != 0x1af4 || f->device != 0x1050 || f->class_code != 3 ||
            f->subclass != 0x80 || f->interface) {
            continue;
        }
        sequence = 0;
        frame_sent = partial_sent = false;
        const size_t heap = scene_heap_allocated_bytes();
        const size_t tables = scene_paging_owned_table_count();
        const uint64_t pages = scene_physical_free_pages();
        if (virtio_begin(&pci, f, 0, 0, 16,
                1U + (PIXEL_BYTES + SCENE_PAGE_SIZE - 1U) / SCENE_PAGE_SIZE) && configure(false)) {
            scene_log_line(pci.msix ? "virtio-gpu: MSI-X ready" : "virtio-gpu: polling ready");
            scene_log_u64("virtio-gpu: scanout width ", fb.width);
            scene_log_u64("virtio-gpu: scanout height ", fb.height);
            return &fb;
        }
        const bool started = pci.online;
        scene_virtio_gpu_stop();
        if (started && !pci.owner && heap == scene_heap_allocated_bytes() &&
            tables == scene_paging_owned_table_count() && pages == scene_physical_free_pages()) {
            scene_log_line("virtio-gpu: device released, heap, tables and pages restored");
        }
        scene_log_line("virtio-gpu: initialization failed");
        return 0;
    }
    scene_log_line("virtio-gpu: non-VGA device absent");
    return 0;
}

bool scene_virtio_gpu_present(const struct scene_blit *area) {
    if (!fb.address || !area || !area->width || !area->height ||
        area->x >= fb.width || area->width > fb.width - area->x ||
        area->y >= fb.height || area->height > fb.height - area->y) {
        return false;
    }
    volatile uint32_t *config = (volatile uint32_t *)pci.config;
    if (!virtio_healthy(&pci) || ((config[0] & DISPLAY_EVENT) && !display_info(0)) ||
        !update((struct rect){area->x, area->y, area->width, area->height})) {
        /* No row workers or pending waiters remain. Retry exactly once
         * with a new resource and a full transfer, even for a tiny blit. */
        const uint64_t interrupts = __atomic_load_n(&pci.interrupts, __ATOMIC_RELAXED);
        if (!virtio_restart(&pci) || !configure(true)) {
            return false;
        }
        scene_log_u64("virtio-gpu: recovery MSI-X interrupts ",
            __atomic_load_n(&pci.interrupts, __ATOMIC_RELAXED) - interrupts);
        scene_log_line("virtio-gpu: reset recovered, full scanout restored");
    } else if (!partial_sent && (area->x || area->y)) {
        partial_sent = true;
        scene_log_line("virtio-gpu: partial transfer and flush complete");
    }
    if (!frame_sent) {
        frame_sent = true;
        scene_log_u64("virtio-gpu: first present, MSI-X interrupts ",
            __atomic_load_n(&pci.interrupts, __ATOMIC_RELAXED));
    }
    return true;
}
