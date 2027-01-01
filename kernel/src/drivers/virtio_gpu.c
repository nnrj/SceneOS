#include "virtio_pci.h"
#include "virgl.h"
#include "../core/thread_internal.h"

#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/virtio_gpu.h>

/* VIRTIO 1.2 section 5.7 and the VirGL extension. A single non-VGA device
 * owns either the 2D scanout or two off-screen textures with separate DMA. */
#define TIMEOUT_NS UINT64_C(2000000000)
#define SURFACE 1U
#define VIRGL UINT64_C(1)
#define CONTEXT 1U
#define BGRX 2U
#define FENCE 1U
#define DISPLAY_EVENT 1U
#define MAX_OUTPUTS 16U
#define MAX_WIDTH 1920U
#define MAX_HEIGHT 1080U
#define MAX_SCANOUT_BYTES (MAX_WIDTH * MAX_HEIGHT * 4U)

enum {
    DISPLAY_INFO = 0x100, CREATE = 0x101, SCANOUT = 0x103, FLUSH = 0x104,
    TRANSFER = 0x105, ATTACH = 0x106, CAPSET_INFO = 0x108, CAPSET = 0x109,
    CTX_CREATE = 0x200, CTX_ATTACH = 0x202, CREATE_3D = 0x204,
    TRANSFER_3D = 0x205, DOWNLOAD_3D = 0x206, SUBMIT_3D = 0x207,
    OK = 0x1100, OUTPUTS = 0x1101, INFO = 0x1102, CAPS = 0x1103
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
        struct { uint32_t index, padding; } query;
        struct { uint32_t id, version; } caps;
        struct { uint32_t length, init; char name[64]; } context;
        struct {
            uint32_t id, target, format, bind, width, height, depth, layers, level, samples, flags, padding;
        } texture;
        struct { uint32_t id, padding; } bind;
        struct {
            uint32_t x, y, z, width, height, depth;
            uint64_t offset;
            uint32_t id, level, stride, layer;
        } upload;
    };
};

struct rendering {
    struct header header;
    struct virgl_stream stream;
};

struct capabilities {
    uint32_t version, sampler[16], render[16], depth[16], vertex[16], flags, glsl;
    uint32_t layers, stream_outputs, dual_targets, targets, samples, primitives;
    uint32_t texel_buffer, uniforms, viewports, gather;
};

struct reply {
    struct header header;
    union {
        struct output display[MAX_OUTPUTS];
        struct { uint32_t id, version, bytes, padding; } info;
        struct capabilities caps;
    };
};

struct control {
    _Alignas(16) struct virtio_ring commands, cursor;
    union { struct request request; struct rendering rendering; };
    struct reply response;
};

_Static_assert(sizeof(struct header) == 24 && sizeof(struct rect) == 16 &&
    sizeof(struct reply) == 408 && sizeof(struct request) == 96 &&
    sizeof(struct capabilities) == 308 && offsetof(struct rendering, stream.words) == 32 &&
    offsetof(struct request, upload.offset) == 48 &&
    offsetof(struct request, attach.bus) == 32 && offsetof(struct request, transfer.offset) == 40,
    "virtio-gpu command layout");
_Static_assert(sizeof(struct control) <= SCENE_PAGE_SIZE, "virtio-gpu control page");

static struct virtio_pci pci;
static struct virtio_queue controlq, cursorq;
static struct scene_framebuffer fb;
static const struct scene_framebuffer *primary;
static uint64_t sequence;
static bool frame_sent, partial_sent;
static bool depth_capable, depth_ready, depth_failed, projected;
static uint32_t reported_width, reported_layers;

bool scene_virtio_gpu_spatial(void) {
    return primary && depth_capable && !depth_failed;
}

static bool ready(void *context) {
    return virtio_ready(context);
}

/* One command in flight. Keep both staging areas pinned while geometry
 * or image transfers are outstanding. VirGL configuration responses are
 * synchronous, data transfers and draws use the 32-bit renderer timeline. */
static bool command(void *request, uint32_t length, uint32_t expected, uint32_t bytes) {
    struct header *header = request;
    const bool render = header->type == SUBMIT_3D;
    if (!virtio_healthy(&pci) || !scene_arch_interrupts_enabled() ||
        scene_cpu_current() || length < sizeof(*header) ||
        length > (render ? sizeof(struct rendering) : sizeof(struct request)) ||
        bytes < sizeof(struct header) || bytes > sizeof(struct reply)) {
        return false;
    }
    struct control *page = pci.dma.cpu;
    const bool fenced = !(pci.features & VIRGL) || header->type == TRANSFER_3D ||
        header->type == SUBMIT_3D || header->type == DOWNLOAD_3D;
    /* The sole previous fence was consumed (or the queue reset) before
     * reuse. Skip zero when the renderer's shorter timeline wraps. */
    if (sequence == ((pci.features & VIRGL) ? UINT32_MAX : UINT64_MAX)) {
        sequence = 0;
    }
    header->flags = fenced ? FENCE : 0;
    header->fence = fenced ? ++sequence : 0;
    memcpy((uint8_t *)page + offsetof(struct control, request), request, length);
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
            scene_log_u64("virtio-gpu: command timeout ", header->type);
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
        scene_log_u64("virtio-gpu: invalid completion for ", header->type);
        return false;
    }
    const struct header h = page->response.header;
    if (h.type != expected || h.flags != header->flags || h.fence != header->fence ||
        h.context != (fenced ? header->context : 0) || h.reserved) {
        scene_log_u64("virtio-gpu: rejected response ", h.type);
        return false;
    }
    return true;
}

static bool submit(struct request *req, uint32_t length) {
    return command(req, length, OK, sizeof(struct header));
}

static bool virgl_context(void) {
    const struct control *page = pci.dma.cpu;
    const volatile uint32_t *config = (volatile uint32_t *)pci.config;
    const uint32_t sets = config[3];
    if (!sets || sets > 16) {
        return false;
    }
    for (uint32_t i = 0; i < sets; ++i) {
        struct request query = {.header.type = CAPSET_INFO, .query.index = i};
        if (!command(&query, sizeof(struct header) + sizeof(query.query), INFO,
                sizeof(struct header) + sizeof(page->response.info))) {
            return false;
        }
        if (page->response.info.id != 1) {
            continue;
        }
        const uint32_t size = page->response.info.bytes;
        if (!page->response.info.version || size != sizeof(struct capabilities)) {
            return false;
        }
        struct request caps = {.header.type = CAPSET, .caps = {1, 1}};
        if (!command(&caps, sizeof(struct header) + sizeof(caps.caps), CAPS,
                sizeof(struct header) + size)) {
            return false;
        }
        const struct capabilities *c = &page->response.caps;
        const unsigned bit = 1U << (VIRGL_RGBA8 % 32);
        scene_log_u64("virtio-gpu: VirGL GLSL ", c->glsl);
        /* Some v1 renderers only advertise depth formats in the sampler
         * map. Confirm actual attachment and occlusion before first use. */
        depth_capable = ((c->depth[VIRGL_Z16 / 32] | c->sampler[VIRGL_Z16 / 32]) &
            (1U << (VIRGL_Z16 % 32))) != 0;
        if (!c->version || !c->targets || !(c->render[VIRGL_RGBA8 / 32] & bit) ||
            !(c->sampler[VIRGL_RGBA8 / 32] & bit) ||
            !(c->primitives & (1U << 4)) || c->glsl < 130) {
            return false;
        }
        struct request create = {.header = {.type = CTX_CREATE, .context = CONTEXT},
            .context = {.length = 7, .name = "SceneOS"}};
        return submit(&create, sizeof(struct header) + sizeof(create.context));
    }
    return false;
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
        if (count == 0 || count > MAX_OUTPUTS ||
                !command(&query, sizeof(struct header), OUTPUTS, sizeof(struct reply))) {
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

static bool render(struct rendering *req) {
    const uint32_t size = req->stream.size;
    return size && !(size & 3U) && size <= sizeof(req->stream.words) &&
        command(req, 32U + size, OK, sizeof(struct header));
}

static bool resource(uint32_t id, struct rect mode) {
    const bool buffer = id == VIRGL_VERTICES, depth = id == VIRGL_DEPTH;
    struct request create = {.header.type = CREATE_3D, .texture = {
        .id = id, .target = buffer ? 0 : 2, .format = buffer ? 64 : depth ? VIRGL_Z16 : VIRGL_RGBA8,
        .bind = buffer ? 16 : depth ? 1 : 10, .width = buffer ? VIRGL_VERTEX_BYTES : mode.width,
        .height = buffer ? 1 : mode.height, .depth = 1, .layers = 1
    }};
    struct request bind = {.header = {.type = CTX_ATTACH, .context = CONTEXT}, .bind.id = id};
    if (!submit(&create, sizeof(struct header) + sizeof(create.texture)) ||
        !submit(&bind, sizeof(struct header) + sizeof(bind.bind))) {
        return false;
    }
    if (buffer || depth) {
        return true;
    }
    struct request attach = {.header.type = ATTACH, .attach = {
        .id = id, .entries = 1, .bytes = mode.width * mode.height * 4U,
        .bus = pci.dma.bus + SCENE_PAGE_SIZE + (id == VIRGL_TARGET ? mode.width * mode.height * 4U : 0)
    }};
    return submit(&attach, sizeof(struct header) + sizeof(attach.attach));
}

static bool setup_renderer(struct rect mode) {
    depth_ready = false;
    if (!virgl_context() || !resource(VIRGL_SOURCE, mode) ||
        !resource(VIRGL_TARGET, mode) || !resource(VIRGL_VERTICES, mode)) {
        return false;
    }
    struct rendering init = {.header = {.type = SUBMIT_3D, .context = CONTEXT}};
    virgl_pipeline(&init.stream, mode.width, mode.height);
    return render(&init);
}

static bool texture_transfer(struct rect rect, bool download) {
    struct request req = {.header = {
        .type = download ? DOWNLOAD_3D : TRANSFER_3D, .context = CONTEXT
    }, .upload = {
        .x = rect.x, .y = rect.y, .width = rect.width, .height = rect.height, .depth = 1,
        .offset = rect.y * fb.pitch + rect.x * 4U, .id = download ? VIRGL_TARGET : VIRGL_SOURCE,
        .stride = (uint32_t)fb.pitch
    }};
    return submit(&req, sizeof(struct header) + sizeof(req.upload));
}

/* Inverse of floor(pixel * logical / physical), also at the right edge.
 * All dimensions have already been checked against MAX_WIDTH/MAX_HEIGHT. */
static uint32_t edge(uint32_t value, uint32_t logical, uint32_t physical) {
    return (value * physical + logical - 1U) / logical;
}

struct probe {
    uint32_t x, y, pixel, slack;
};

/* Compute just the expected corners and one point per surface. For
 * translucent layers tolerate one UNORM rounding step per composition.
 * Opaque input resets that tolerance. The rest is drawn by the renderer. */
static void sample(struct probe *p, uint32_t color, bool overlay) {
    const uint32_t alpha = color >> 24;
    if (!overlay || alpha == 255U) {
        p->pixel = color;
        p->slack = 0;
    } else if (alpha) {
        uint32_t rgb = 0;
        for (unsigned bits = 0; bits < 24; bits += 8) {
            const uint32_t src = (color >> bits) & 255U;
            const uint32_t dst = (p->pixel >> bits) & 255U;
            rgb |= ((src * alpha + dst * (255U - alpha) + 127U) / 255U) << bits;
        }
        p->pixel = rgb;
        ++p->slack;
    }
}

static bool matches(const struct probe *p, uint32_t color) {
    for (unsigned bits = 0; bits < 24; bits += 8) {
        const uint32_t actual = (color >> bits) & 255U;
        const uint32_t expected = (p->pixel >> bits) & 255U;
        if (actual > expected + p->slack || expected > actual + p->slack) {
            return false;
        }
    }
    return true;
}

static struct rect scale(const struct scene_blit *src, uint32_t width, uint32_t height) {
    const uint32_t w = (uint32_t)fb.width, h = (uint32_t)fb.height;
    const uint32_t left = edge(src->x, width, w), top = edge(src->y, height, h);
    return (struct rect){left, top, edge(src->x + src->width, width, w) - left,
        edge(src->y + src->height, height, h) - top};
}

/* Use only private textures. Draw the smaller near plane first. A device
 * that ignores Z will return the far color at both sample positions. */
static bool depth_test(uint32_t w, uint32_t h) {
    if (!resource(VIRGL_DEPTH, (struct rect){0, 0, w, h})) {
        return false;
    }
    struct rendering req = {.header = {.type = SUBMIT_3D, .context = CONTEXT}};
    virgl_depth_setup(&req.stream, w, h);
    if (!render(&req)) {
        return false;
    }
    const uint32_t colors[] = {0xff38ac61U, 0xffce4931U};
    const struct scene_plane probes[] = {
        {.image = {.width = 1, .height = 1}, .left = -192, .right = 192, .top = -128,
            .bottom = 128, .left_depth = 1024, .right_depth = 1024},
        {.image = {.width = 1, .height = 1}, .left = -768, .right = 768, .top = -512,
            .bottom = 512, .left_depth = 2048, .right_depth = 2048}
    };
    for (uint32_t i = 0; i < 2; ++i) {
        *(volatile uint32_t *)fb.address = colors[i];
        virgl_project(&req.stream, &probes[i], i == 0);
        if (!texture_transfer((struct rect){0, 0, 1, 1}, false) || !render(&req)) {
            return false;
        }
    }
    volatile uint32_t *row = (volatile uint32_t *)(fb.address + fb.pitch * fb.height + (h / 2U) * fb.pitch);
    const uint32_t x = w / 2U, y = w * 5U / 8U;
    row[x] = row[y] = 0;
    if (!texture_transfer((struct rect){x, h / 2U, y - x + 1U, 1}, true)) {
        return false;
    }
    if (row[x] != colors[0] || row[y] != colors[1]) {
        scene_log_line("virtio-gpu: VirGL depth readback mismatch");
        return false;
    }
    scene_log_line("virtio-gpu: VirGL near and far depth verified");
    return true;
}

static int64_t draw(const struct scene_blit *layers, uint32_t count,
        uint32_t width, uint32_t height, scene_gpu_stage stage, const struct scene_plane *planes) {
    const uint32_t w = (uint32_t)fb.width, h = (uint32_t)fb.height;
    if (planes && !depth_ready) {
        if (!scene_virtio_gpu_spatial()) {
            return -SCENE_ENODEV;
        }
        if (!depth_test(w, h)) {
            depth_failed = true;
            return -SCENE_EIO;
        }
        depth_ready = true;
    }
    const uint32_t probes = planes ? 2U : count + 2U;
    const struct scene_blit base = layers[0];
    const struct rect dst = scale(&base, width, height);
    const volatile uint32_t *pixels = (const volatile uint32_t *)fb.address;
    volatile uint32_t *readback = (volatile uint32_t *)(fb.address + fb.pitch * fb.height);
    struct probe points[SCENE_LAYER_MAX + 2U] = {
        {.x = base.x, .y = base.y},
        {.x = base.x + base.width - 1U, .y = base.y + base.height - 1U}
    };
    for (uint32_t i = 0; i + 2U < probes; ++i) {
        points[2U + i].x = layers[i].x + layers[i].width / 2U;
        points[2U + i].y = layers[i].y + layers[i].height / 2U;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const struct scene_blit *layer = &layers[i];
        const struct rect src = {layer->x, layer->y, layer->width, layer->height};
        const struct rect clip = scale(layer, width, height);
        const int64_t copied = stage(*layer);
        if (copied) {
            return copied;
        }
        const bool middle = planes && i && i + 1U < count;
        for (uint32_t j = 0; !middle && j < probes; ++j) {
            struct probe *p = &points[j];
            if (p->x - src.x < src.width && p->y - src.y < src.height) {
                sample(p, pixels[p->y * w + p->x], i != 0);
            }
        }
        struct rendering req = {.header = {.type = SUBMIT_3D, .context = CONTEXT}};
        if (middle) {
            virgl_project(&req.stream, &planes[i], i == 1U);
        } else {
            virgl_draw(&req.stream, w, h, width, height, clip.x, clip.y,
                clip.x + clip.width, clip.y + clip.height, i != 0);
        }
        if (!texture_transfer(src, false) || !render(&req)) {
            return -SCENE_EIO;
        }
    }
    /* Do not modify the primary until every input has been validated,
     * the draw fences have retired and a fresh readback was observed. */
    for (uint32_t j = 0; j < probes; ++j) {
        struct probe *p = &points[j];
        /* For tiny logical canvases the first physical pixel of the last
         * texel can fall inside a plane. Probe the actual outer corner. */
        p->x = planes && j == 1 ? w - 1U : edge(p->x, width, w);
        p->y = planes && j == 1 ? h - 1U : edge(p->y, height, h);
        readback[p->y * w + p->x] = p->pixel ^ 0x00808080U;
    }
    if (!texture_transfer(dst, true)) {
        return -SCENE_EIO;
    }
    for (uint32_t j = 0; j < probes; ++j) {
        const struct probe *p = &points[j];
        if (!matches(p, readback[p->y * w + p->x])) {
            scene_log_line("virtio-gpu: VirGL readback mismatch");
            return -SCENE_EIO;
        }
    }
    for (uint32_t row = dst.y; row < dst.y + dst.height; ++row) {
        volatile uint32_t *out = (volatile uint32_t *)(primary->address + row * primary->pitch);
        for (uint32_t x = dst.x; x < dst.x + dst.width; ++x) {
            out[x] = readback[row * w + x];
        }
    }
    if (planes && !projected) {
        scene_log_line("virtio-gpu: VirGL perspective frame complete");
        projected = true;
    }
    if (reported_width != width) {
        reported_width = width;
        scene_log_u64("virtio-gpu: VirGL rendered logical width ", width);
    }
    if (count > reported_layers) {
        reported_layers = count;
        scene_log_u64("virtio-gpu: VirGL composed layers ", count);
    }
    return 0;
}

static bool update(struct rect rect) {
    struct request transfer = {.header.type = TRANSFER, .transfer = {
        .rect = rect, .offset = rect.y * fb.pitch + rect.x * 4U, .id = SURFACE
    }};
    struct request flush = {.header.type = FLUSH, .flush = {.rect = rect, .id = SURFACE}};
    return submit(&transfer, sizeof(struct header) + sizeof(transfer.transfer)) &&
        submit(&flush, sizeof(struct header) + sizeof(flush.flush));
}

static bool setup_scanout(struct rect mode) {
    struct request create = {.header.type = CREATE, .create = {SURFACE, BGRX, mode.width, mode.height}};
    struct request attach = {.header.type = ATTACH, .attach = {
        .id = SURFACE, .entries = 1, .bus = pci.dma.bus + SCENE_PAGE_SIZE,
        .bytes = mode.width * mode.height * 4U
    }};
    struct request output = {.header.type = SCANOUT, .scanout = {mode, 0, SURFACE}};
    return submit(&create, sizeof(struct header) + sizeof(create.create)) &&
        submit(&attach, sizeof(struct header) + sizeof(attach.attach)) &&
        submit(&output, sizeof(struct header) + sizeof(output.scanout));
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
    if (!display_info(restore || primary ? 0 : &mode)) {
        return false;
    }
    if (primary) {
        mode.width = (uint32_t)primary->width;
        mode.height = (uint32_t)primary->height;
    }
    if (!(primary ? setup_renderer(mode) : setup_scanout(mode))) {
        return false;
    }
    fb = (struct scene_framebuffer){
        .address = (uint8_t *)pci.dma.cpu + SCENE_PAGE_SIZE,
        .width = mode.width, .height = mode.height, .pitch = mode.width * 4U,
        .bits_per_pixel = 32, .red_mask_size = 8, .red_mask_shift = 16,
        .green_mask_size = 8, .green_mask_shift = 8, .blue_mask_size = 8,
        .blue_mask_shift = 0
    };
    return primary || update(mode);
}

void scene_virtio_gpu_stop(void) {
    primary = 0;
    fb = (struct scene_framebuffer){0};
    if (!virtio_stop(&pci)) {
        scene_log_line("virtio-gpu: reset failed, resources remain pinned");
    }
}

const struct scene_framebuffer *scene_virtio_gpu_start(const struct scene_framebuffer *output) {
    if (output && (output->width > MAX_WIDTH || output->height > MAX_HEIGHT ||
         output->red_mask_shift != 16 || output->green_mask_shift != 8 || output->blue_mask_shift)) {
        return 0;
    }
    if (!scene_thread_bootstrap() || pci.owner) {
        return 0;
    }
    for (size_t i = 0; i < scene_pci_count(); ++i) {
        const struct scene_pci_function *f = scene_pci_at(i);
        if (f->vendor != 0x1af4 || f->device != 0x1050 || f->class_code != 3 ||
            f->subclass != 0x80 || f->interface) {
            continue;
        }
        primary = output;
        reported_width = reported_layers = 0;
        sequence = 0;
        frame_sent = partial_sent = depth_failed = projected = false;
        const size_t heap = scene_heap_allocated_bytes();
        const size_t tables = scene_paging_owned_table_count();
        const uint64_t pages = scene_physical_free_pages();
        /* Only the 2D path must allocate before discovering the output size. */
        const size_t bytes = output ? output->width * output->height * 8U : MAX_SCANOUT_BYTES;
        if (virtio_begin(&pci, f, output ? VIRGL : 0, 0, 16,
                1U + (bytes + SCENE_PAGE_SIZE - 1U) / SCENE_PAGE_SIZE) && configure(false)) {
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

int64_t scene_virtio_gpu_present(const struct scene_blit *area, uint32_t count,
        uint32_t width, uint32_t height, scene_gpu_stage stage, const struct scene_plane *planes) {
    if (!fb.address || !area || !stage || !count || count > SCENE_LAYER_MAX ||
        width > fb.width || height > fb.height || (!primary && count != 1U)) {
        return -SCENE_EINVAL;
    }
    const struct rect rect = {area->x, area->y, area->width, area->height};
    if (!primary) {
        const int64_t copied = stage(*area);
        if (copied) {
            return copied;
        }
    }
    volatile uint32_t *config = (volatile uint32_t *)pci.config;
    int64_t result = -SCENE_EIO;
    if (virtio_healthy(&pci) && (!(config[0] & DISPLAY_EVENT) || display_info(0))) {
        result = primary ? draw(area, count, width, height, stage, planes) : (update(rect) ? 0 : -SCENE_EIO);
    }
    if (result == -SCENE_EIO) {
        /* A reset discards all texture contents. Replay every layer of the
         * current region. The intact VGA retains all other regions. */
        const uint64_t interrupts = __atomic_load_n(&pci.interrupts, __ATOMIC_RELAXED);
        if (!virtio_restart(&pci) || !configure(true)) {
            return -SCENE_EIO;
        }
        if (primary) {
            result = draw(area, count, width, height, stage, planes);
            if (result) {
                return result;
            }
        }
        scene_log_u64("virtio-gpu: recovery MSI-X interrupts ",
            __atomic_load_n(&pci.interrupts, __ATOMIC_RELAXED) - interrupts);
        scene_log_line(primary ? "virtio-gpu: reset recovered, VirGL region replayed" :
            "virtio-gpu: reset recovered, full scanout restored");
    } else if (result) {
        return result;
    } else if (!partial_sent && (area->x || area->y)) {
        partial_sent = true;
        scene_log_line(primary ? "virtio-gpu: partial VirGL draw and readback complete" :
            "virtio-gpu: partial transfer and flush complete");
    }
    if (!frame_sent) {
        frame_sent = true;
        scene_log_u64("virtio-gpu: first present, MSI-X interrupts ",
            __atomic_load_n(&pci.interrupts, __ATOMIC_RELAXED));
    }
    return 0;
}
