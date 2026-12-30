#include <scene/cpu.h>
#include <scene/display.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/text_input.h>
#include <scene/thread.h>
#include <scene/virtio_gpu.h>

static const struct scene_framebuffer *screen;
static const struct scene_framebuffer *firmware;
static bool gpu;
static scene_pid owner;
static bool pending;
static bool parallel_reported;
static struct scene_input_event buffered;
static int32_t pointer_x, pointer_y;

bool scene_display_init(const struct scene_framebuffer *fb) {
    if (fb != 0 && fb->address != 0 && fb->bits_per_pixel == 32U && fb->width >= 640U &&
        fb->height >= 480U && fb->width <= 4096U && fb->height <= 4096U &&
        fb->pitch >= fb->width * 4U && fb->pitch <= 65536U &&
        fb->red_mask_size == 8U && fb->green_mask_size == 8U && fb->blue_mask_size == 8U &&
        fb->red_mask_shift <= 24U && fb->green_mask_shift <= 24U && fb->blue_mask_shift <= 24U) {
        const uint32_t red = 255U << fb->red_mask_shift;
        const uint32_t green = 255U << fb->green_mask_shift;
        const uint32_t blue = 255U << fb->blue_mask_shift;
        if ((red & green) == 0 && (red & blue) == 0 && (blue & green) == 0) {
            screen = fb;
            return true;
        }
    }
    return false;
}

bool scene_display_start_gpu(bool virgl) {
    if (gpu || virgl != (screen != 0)) {
        return false;
    }
    const struct scene_framebuffer *original = screen;
    const struct scene_framebuffer *fb = scene_virtio_gpu_start(original);
    if (!fb) {
        return false;
    }
    if (!scene_display_init(fb)) {
        scene_virtio_gpu_stop();
        return false;
    }
    firmware = original;
    gpu = true;
    return true;
}

void scene_display_grant(scene_pid pid) {
    owner = pid;
    pending = false;
    if (screen) {
        pointer_x = (int32_t)screen->width / 2;
        pointer_y = (int32_t)screen->height / 2;
    }
}

bool scene_display_lost(void) {
    return owner && !screen;
}

struct blit_task {
    struct scene_blit area;
    scene_space_id space;
    uint32_t participants;
    bool complete[SCENE_BOOT_MAX_CPUS];
};

/* A synchronous call keeps the desktop's space pinned. Secondary CPUs
 * use checked copies from that explicit space, never a user pointer. */
static void present_rows(size_t cpu, void *context) {
    struct blit_task *task = context;
    const struct scene_blit area = task->area;
    const uint32_t first = area.height * (uint32_t)cpu / task->participants;
    const uint32_t end = area.height * ((uint32_t)cpu + 1U) / task->participants;
    const bool native = screen->red_mask_shift == 16 && screen->green_mask_shift == 8 &&
        screen->blue_mask_shift == 0;
    for (uint32_t row = first; row < end; ++row) {
        volatile uint32_t *dest = (volatile uint32_t *)(screen->address +
            (area.y + row) * screen->pitch) + area.x;
        const uintptr_t src = area.pixels + 4U * area.stride * row;
        uint32_t pixels[1024];
        for (uint32_t col = 0; col < area.width;) {
            const uint32_t count = area.width - col > 1024U ? 1024U : area.width - col;
            if (!scene_space_read(task->space, src + col * 4U, pixels, count * 4U)) {
                return;
            }
            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t rgb = pixels[i];
                dest[col + i] = native ? rgb :
                    (((rgb >> 16U) & 255U) << screen->red_mask_shift) |
                    (((rgb >> 8U) & 255U) << screen->green_mask_shift) |
                    ((rgb & 255U) << screen->blue_mask_shift);
            }
            col += count;
        }
    }
    task->complete[cpu] = true;
}

static int64_t copy_pixels(struct scene_blit area) {
    struct blit_task task = {.area = area, .space = scene_space_current()};
    task.participants = area.width * area.height >= 65536U ? (uint32_t)scene_cpu_count() : 1U;
    const size_t used = task.participants > 1U ? scene_thread_parallel_for(present_rows, &task) : 0;
    if (!used) {
        task.participants = 1U;
        present_rows(0, &task);
    }
    for (size_t i = 0; i < task.participants; ++i) {
        if (!task.complete[i]) {
            return -SCENE_EFAULT;
        }
    }
    if (used > 1U && !parallel_reported) {
        parallel_reported = true;
        scene_log_u64("Display copy CPUs: ", used);
        scene_log_line("Display worker threads joined");
    }
    return 0;
}

/* The first layer defines both the damaged area and the opaque base.
 * Snapshot and validate every descriptor before touching staging memory. */
static int64_t present(uintptr_t address, uint64_t count, uint64_t width, uint64_t height,
        bool renderer_required, const struct scene_plane *planes) {
    if (!count || count > SCENE_LAYER_MAX) {
        return -SCENE_EINVAL;
    }
    struct scene_blit layers[SCENE_LAYER_MAX];
    if (planes) {
        for (size_t i = 0; i < count; ++i) {
            layers[i] = planes[i].image;
        }
    } else if (!scene_space_read(scene_space_current(), address, layers, count * sizeof(*layers))) {
        return -SCENE_EFAULT;
    }
    if (!width || !height || width > screen->width || height > screen->height) {
        return -SCENE_EINVAL;
    }
    const struct scene_blit base = layers[0];
    for (size_t i = 0; i < count; ++i) {
        const struct scene_blit area = layers[i];
        if (area.reserved || !area.width || !area.height ||
            area.x >= width || area.y >= height ||
            area.width > width - area.x || area.height > height - area.y ||
            area.x < base.x || area.y < base.y ||
            area.x + area.width > base.x + base.width || area.y + area.height > base.y + base.height ||
            area.stride < area.width || area.stride > 4096U || area.pixels >= SCENE_USER_LIMIT) {
            return -SCENE_EINVAL;
        }
    }
    if (renderer_required && (!firmware || (planes && !scene_virtio_gpu_spatial()))) {
        return -SCENE_ENODEV;
    }
    if (!gpu) {
        return copy_pixels(base);
    }
    const int64_t result = scene_virtio_gpu_present(layers, (uint32_t)count,
        (uint32_t)width, (uint32_t)height, copy_pixels, planes);
    if (result != -SCENE_EIO) {
        return result;
    }
    /* A separate primary retains the last good image. Retry from the
     * original caller, never from an unconfirmed device buffer. */
    screen = firmware;
    firmware = 0;
    gpu = false;
    scene_virtio_gpu_stop();
    if (screen) {
        scene_log_line("VirGL lost, continuing on firmware framebuffer");
        return renderer_required ? -SCENE_ENODEV : copy_pixels(base);
    }
    scene_log_line("virtio-gpu: presentation failed");
    return -SCENE_EIO;
}

/* Keep the projection inside the framebuffer, clear of both readback
 * probes. A positive projected width also excludes folded triangles. */
static bool valid_plane(const struct scene_plane *p, bool flat) {
    if (flat) {
        return !(p->left || p->right || p->top || p->bottom || p->left_depth || p->right_depth);
    }
    if (p->image.x || p->image.y || p->left_depth < 768 || p->left_depth > 8192 ||
        p->right_depth < 768 || p->right_depth > 8192) {
        return false;
    }
    const int32_t l = (int32_t)p->left_depth, r = (int32_t)p->right_depth;
    const int32_t bound = (l < r ? l : r) * 15 / 16;
    return p->left >= -(l * 15 / 16) && p->left <= l * 15 / 16 &&
        p->right >= -(r * 15 / 16) && p->right <= r * 15 / 16 &&
        p->top >= -bound && p->bottom <= bound && p->top < p->bottom &&
        p->left < p->right && p->left * r < p->right * l;
}

int64_t scene_display_compose(uintptr_t address, uint64_t count, uint64_t width,
        uint64_t height, bool spatial) {
    if (!owner || scene_process_current() != owner) {
        return -SCENE_EACCES;
    }
    if (!screen) {
        return -SCENE_ENOENT;
    }
    if (!(address | count | width | height)) {
        return firmware && (!spatial || scene_virtio_gpu_spatial())
            ? (int64_t)SCENE_LAYER_MAX : -SCENE_ENODEV;
    }
    if (!spatial) {
        return present(address, count, width, height, true, 0);
    }
    struct scene_plane planes[SCENE_LAYER_MAX];
    if (count < 3 || count > SCENE_LAYER_MAX) {
        return -SCENE_EINVAL;
    }
    if (!scene_space_read(scene_space_current(), address, planes, count * sizeof(*planes))) {
        return -SCENE_EFAULT;
    }
    if (planes[0].image.width != width || planes[0].image.height != height) {
        return -SCENE_EINVAL;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!valid_plane(&planes[i], i == 0 || i + 1 == count)) {
            return -SCENE_EINVAL;
        }
    }
    return present(address, count, width, height, true, planes);
}

static uint32_t key_value(const struct scene_input_event *raw) {
    const uint32_t code = scene_key_action(raw->key.code, raw->key.modifiers);
    if ((raw->key.modifiers & SCENE_KEY_MODIFIER_CONTROL) != 0) {
        if (code == SCENE_KEY_D) {
            return 4;
        }
        if (code == SCENE_KEY_C) {
            return 3;
        }
    }
    switch (code) {
        case SCENE_KEY_ESCAPE: return 27;
        case SCENE_KEY_ENTER: return '\n';
        case SCENE_KEY_BACKSPACE: return '\b';
        case SCENE_KEY_TAB: return '\t';
        case SCENE_KEY_LEFT: return SCENE_SPECIAL_LEFT;
        case SCENE_KEY_RIGHT: return SCENE_SPECIAL_RIGHT;
        case SCENE_KEY_UP: return SCENE_SPECIAL_UP;
        case SCENE_KEY_DOWN: return SCENE_SPECIAL_DOWN;
        case SCENE_KEY_DELETE: return SCENE_SPECIAL_DELETE;
        case SCENE_KEY_HOME: return SCENE_SPECIAL_HOME;
        case SCENE_KEY_END: return SCENE_SPECIAL_END;
        default: {
            struct scene_text_event text;
            return scene_text_input_translate(SCENE_KEYBOARD_LAYOUT_US, raw, &text)
                ? text.codepoint : 0;
        }
    }
}

static int32_t coordinate(int32_t old, int32_t value, bool absolute, uint64_t extent) {
    if (absolute) {
        return (int32_t)(((uint64_t)value * (extent - 1) + UINT16_MAX / 2) / UINT16_MAX);
    }
    const int64_t pos = (int64_t)old + value;
    return pos < 0 ? 0 : pos >= (int64_t)extent ? (int32_t)extent - 1 : (int32_t)pos;
}

static int64_t input(uintptr_t address, uint64_t deadline, bool raw_keys, bool allow_absolute) {
    for (;;) {
        if (!pending) {
            const enum scene_wait_result result = scene_input_wait_until(&buffered, deadline);
            if (result != SCENE_WAIT_SATISFIED) {
                return result == SCENE_WAIT_TIMED_OUT ? 0 : -SCENE_ECANCELED;
            }
            pending = true;
        }
        struct scene_raw_event out = {
            .sequence = buffered.sequence, .dropped = scene_input_dropped()
        };
        int32_t x = pointer_x, y = pointer_y;
        if (buffered.type == SCENE_INPUT_EVENT_POINTER) {
            const bool absolute = buffered.pointer.absolute;
            x = coordinate(pointer_x, buffered.pointer.delta_x, absolute, screen->width);
            y = coordinate(pointer_y, buffered.pointer.delta_y, absolute, screen->height);
            out.event = (struct scene_event){
                .type = SCENE_EVENT_POINTER, .dx = buffered.pointer.delta_x,
                .dy = buffered.pointer.delta_y, .wheel = buffered.pointer.wheel_delta,
                .horizontal = buffered.pointer.horizontal_delta,
                .buttons = buffered.pointer.buttons, .changed = buffered.pointer.changed_buttons
            };
            if (absolute) {
                out.flags = allow_absolute ? SCENE_RAW_ABSOLUTE : 0;
                out.event.dx = allow_absolute ? x : x - pointer_x;
                out.event.dy = allow_absolute ? y : y - pointer_y;
            }
        } else if (raw_keys) {
            out.event = (struct scene_event){
                .type = SCENE_EVENT_KEYCODE, .key = (uint32_t)buffered.key.code,
                .modifiers = buffered.key.modifiers
            };
            out.flags = (buffered.key.pressed ? SCENE_RAW_PRESSED : 0U) |
                (buffered.key.repeat ? SCENE_RAW_REPEAT : 0U);
        } else {
            const uint32_t key = buffered.key.pressed ? key_value(&buffered) : 0;
            if (key == 0) {
                pending = false;
                continue;
            }
            out.event = (struct scene_event){
                .type = SCENE_EVENT_KEY, .key = key, .modifiers = buffered.key.modifiers
            };
        }
        if (buffered.gap) {
            out.flags |= SCENE_RAW_GAP;
        }
        const size_t size = raw_keys ? sizeof(out) : sizeof(out.event);
        if (!scene_space_write(scene_space_current(), address, &out, size)) {
            return -SCENE_EFAULT;
        }
        pointer_x = x;
        pointer_y = y;
        pending = false;
        return 1;
    }
}

int64_t scene_display_call(uint64_t number, uintptr_t address, uint64_t deadline, uint64_t options) {
    if (number == SCENE_SYS_WINDOW_PARENT) {
        return owner != 0 && scene_process_parent() == owner ? (int64_t)owner : -SCENE_EACCES;
    }
    if (owner == 0 || scene_process_current() != owner) {
        return -SCENE_EACCES;
    }
    if (screen == 0) {
        return -SCENE_ENOENT;
    }
    if (number == SCENE_SYS_PRESENT) {
        return present(address, 1, screen->width, screen->height, false, 0);
    }
    if (number == SCENE_SYS_PRESENT_SCALED) {
        return present(address, 1, deadline, options, true, 0);
    }
    if (number == SCENE_SYS_INPUT || number == SCENE_SYS_INPUT_RAW) {
        const bool raw = number == SCENE_SYS_INPUT_RAW;
        if (raw && (options & ~(uint64_t)SCENE_INPUT_ACCEPT_ABSOLUTE)) {
            return -SCENE_EINVAL;
        }
        return input(address, deadline, raw, raw && (options & SCENE_INPUT_ACCEPT_ABSOLUTE));
    }
    const struct scene_display_mode mode = {(uint32_t)screen->width, (uint32_t)screen->height};
    return scene_space_write(scene_space_current(), address, &mode, sizeof(mode))
        ? 0 : -SCENE_EFAULT;
}
