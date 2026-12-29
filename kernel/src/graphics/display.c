#include <scene/cpu.h>
#include <scene/display.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/text_input.h>
#include <scene/thread.h>
#include <scene/virtio_gpu.h>

static const struct scene_framebuffer *screen;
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

bool scene_display_start_gpu(void) {
    if (screen) {
        return false;
    }
    const struct scene_framebuffer *fb = scene_virtio_gpu_start();
    if (!fb) {
        return false;
    }
    if (!scene_display_init(fb)) {
        scene_virtio_gpu_stop();
        return false;
    }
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

static int64_t present(uintptr_t address) {
    struct blit_task task;
    task.space = scene_space_current();
    if (!scene_space_read(task.space, address, &task.area, sizeof(task.area))) {
        return -SCENE_EFAULT;
    }
    const struct scene_blit area = task.area;
    if (area.reserved != 0 || area.width == 0 || area.height == 0 ||
        area.x >= screen->width || area.y >= screen->height ||
        area.width > screen->width - area.x || area.height > screen->height - area.y ||
        area.stride < area.width || area.stride > 4096U || area.pixels >= SCENE_USER_LIMIT) {
        return -SCENE_EINVAL;
    }
    task.participants = area.width * area.height >= 65536U ? (uint32_t)scene_cpu_count() : 1U;
    for (size_t i = 0; i < task.participants; ++i) {
        task.complete[i] = false;
    }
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
    if (gpu && !scene_virtio_gpu_present(&area)) {
        /* Stop new copies before releasing (or quarantining) the DMA pages. */
        screen = 0;
        gpu = false;
        scene_virtio_gpu_stop();
        scene_log_line("virtio-gpu: presentation failed");
        return -SCENE_EIO;
    }
    return 0;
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
        return present(address);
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
