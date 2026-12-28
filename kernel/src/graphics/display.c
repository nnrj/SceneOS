#include <scene/cpu.h>
#include <scene/display.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/text_input.h>

static const struct scene_framebuffer *screen;
static scene_pid owner;
static bool pending;
static bool parallel_reported;
static struct scene_event next;

void scene_display_init(const struct scene_framebuffer *fb) {
    if (fb != 0 && fb->address != 0 && fb->bits_per_pixel == 32U && fb->width > 0 &&
        fb->height > 0 && fb->width <= 4096U && fb->height <= 4096U &&
        fb->pitch >= fb->width * 4U && fb->pitch <= 65536U &&
        fb->red_mask_size == 8U && fb->green_mask_size == 8U && fb->blue_mask_size == 8U &&
        fb->red_mask_shift <= 24U && fb->green_mask_shift <= 24U && fb->blue_mask_shift <= 24U) {
        screen = fb;
    }
}

void scene_display_grant(scene_pid pid) {
    owner = pid;
    pending = false;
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
    if (task.participants == 1U || !scene_cpu_run_all(present_rows, &task)) {
        task.participants = 1U;
        present_rows(0, &task);
    }
    for (size_t i = 0; i < task.participants; ++i) {
        if (!task.complete[i]) {
            return -SCENE_EFAULT;
        }
    }
    if (task.participants > 1U && !parallel_reported) {
        parallel_reported = true;
        scene_log_u64("Display copy CPUs: ", task.participants);
    }
    return 0;
}

static uint32_t key_value(const struct scene_input_event *raw) {
    const enum scene_key_code code = raw->key.code;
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

static int64_t input(uintptr_t address, uint64_t deadline) {
    while (!pending) {
        struct scene_input_event raw;
        const enum scene_wait_result result = scene_input_wait_until(&raw, deadline);
        if (result != SCENE_WAIT_SATISFIED) {
            return result == SCENE_WAIT_TIMED_OUT ? 0 : -SCENE_ECANCELED;
        }
        if (raw.type == SCENE_INPUT_EVENT_POINTER) {
            next = (struct scene_event){
                .type = SCENE_EVENT_POINTER, .dx = raw.pointer.delta_x,
                .dy = raw.pointer.delta_y, .wheel = raw.pointer.wheel_delta,
                .horizontal = raw.pointer.horizontal_delta,
                .buttons = raw.pointer.buttons, .changed = raw.pointer.changed_buttons
            };
        } else if (raw.type == SCENE_INPUT_EVENT_KEY && raw.key.pressed) {
            const uint32_t key = key_value(&raw);
            if (key == 0) {
                continue;
            }
            next = (struct scene_event){
                .type = SCENE_EVENT_KEY, .key = key, .modifiers = raw.key.modifiers
            };
        } else {
            continue;
        }
        pending = true;
    }
    if (!scene_space_write(scene_space_current(), address, &next, sizeof(next))) {
        return -SCENE_EFAULT;
    }
    pending = false;
    return 1;
}

int64_t scene_display_call(uint64_t number, uintptr_t address, uint64_t deadline) {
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
    if (number == SCENE_SYS_INPUT) {
        return input(address, deadline);
    }
    const struct scene_display_mode mode = {(uint32_t)screen->width, (uint32_t)screen->height};
    return scene_space_write(scene_space_current(), address, &mode, sizeof(mode))
        ? 0 : -SCENE_EFAULT;
}
