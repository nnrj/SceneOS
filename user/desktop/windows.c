#include "windows.h"

/* Only this catalog and the launcher know which applications are installed.
 * Legacy sizes serve the original unversioned OPEN request. */
const struct application applications[] = {
    {"Terminal", "/bin/terminal", 0xff176b70, 0xff62d7bd, TERMINAL_W, TERMINAL_H},
    {"Counter", "/bin/counter", 0xffc35332, 0xfffa8c62, COUNTER_W, COUNTER_H},
    {"Calculator", "/bin/calculator", 0xff4c5795, 0xffb1baff, 0, 0},
    [APP_FILES] = {"Files", "/bin/browse", 0xffad6225, 0xffffcb76, 0, 0},
    [APP_SETTINGS] = {"Settings", "/bin/settings", 0xff466071, 0xff9fd3ed, 0, 0}
};
#define APP_COUNT (sizeof(applications) / sizeof(applications[0]))
const int app_count = (int)APP_COUNT;

struct window windows[WINDOWS];
int stacking[WINDOWS], window_count;
int focus = -1;
static struct position {
    int saved, x, y;
} positions[APP_COUNT];

int clamp(int value, int lo, int hi) {
    return value < lo ? lo : (value > hi ? hi : value);
}

int window_from_pid(uint64_t sender) {
    for (int i = 0; sender && i < WINDOWS; ++i) {
        if (windows[i].pid == sender) {
            return i;
        }
    }
    return -1;
}

static void remove_from_stack(int id) {
    for (int i = 0; i < window_count; ++i) {
        if (stacking[i] == id) {
            --window_count;
            memmove(stacking + i, stacking + i + 1,
                (size_t)(window_count - i) * sizeof(stacking[0]));
            return;
        }
    }
}

static void restore_focus(void) {
    cancel_composition();
    focus = -1;
    for (int i = window_count - 1; i >= 0; --i) {
        const int id = stacking[i];
        if (!windows[id].minimized && !windows[id].closing) {
            focus = id;
            break;
        }
    }
}

void activate(int id) {
    if (id < 0 || id >= WINDOWS || !windows[id].pid || windows[id].closing) {
        return;
    }
    /* Activating any client ends Show Desktop. Markers live with the
     * process, so slots reused after exit never inherit a restore. */
    for (int i = 0; i < WINDOWS; ++i) {
        windows[i].shown_before_desktop = 0;
    }
    shortcuts_leave();
    taskbar_cancel();
    if (focus != id) {
        drag_forget_click();
        control_cancel();
        selection_cancel();
        cancel_composition();
    }
    remove_from_stack(id);
    stacking[window_count++] = id;
    focus = id;
    windows[id].minimized = 0;
    redraw = 1;
}

void minimize(int id) {
    drag_forget_click();
    if (focus == id) {
        selection_cancel();
    }
    control_cancel();
    windows[id].minimized = 1;
    if (drag == id) {
        cancel_drag();
    }
    if (focus == id) {
        restore_focus();
    }
    redraw = 1;
}

int desktop_shown(void) {
    for (int i = 0; i < window_count; ++i) {
        const struct window *w = &windows[stacking[i]];
        if (w->shown_before_desktop && !w->closing) {
            return 1;
        }
    }
    return 0;
}

void show_desktop(void) {
    const int restore = desktop_shown();
    shortcuts_leave();
    taskbar_cancel();
    drag_forget_click();
    control_cancel();
    selection_cancel();
    cancel_drag();
    for (int i = 0; i < window_count; ++i) {
        struct window *w = &windows[stacking[i]];
        if (w->closing) {
            continue;
        }
        if (restore) {
            if (w->shown_before_desktop) {
                w->minimized = 0;
            }
            w->shown_before_desktop = 0;
        } else {
            w->shown_before_desktop = !w->minimized;
            w->minimized = 1;
        }
    }
    restore_focus();
    redraw = 1;
}

int launch(int app) {
    if (app == APP_SETTINGS) {
        for (int i = 0; i < WINDOWS; ++i) {
            if (windows[i].pid && windows[i].app == app && !windows[i].closing) {
                activate(i);
                return i;
            }
        }
    }
    if (app < 0 || app >= app_count || window_count >= WINDOWS) {
        return -1;
    }
    int id = 0;
    while (id < WINDOWS && windows[id].pid) {
        ++id;
    }
    if (id == WINDOWS) {
        return -1;
    }
    const char *args[] = {applications[app].path};
    const int64_t pid = spawn(1, args);
    if (pid <= 0) {
        return -1;
    }
    windows[id] = (struct window){.app = app, .pid = (uint64_t)pid};
    activate(id);
    return id;
}

static void place(int id, struct window *w) {
    const int width = w->client.width;
    const int height = w->client.height;
    const int margin = screen.width / 22;
    int x = w->app == 0 ? margin : screen.width - width - margin;
    int y = screen.height / (w->app == 0 ? 7 : 3);
    if (w->app >= PINNED) {
        x = (screen.width - width) / 2;
        y = (screen.height - height - BAR - TITLE) / 2;
    }
    const struct position pos = positions[w->app];
    if (pos.saved) {
        x = pos.x;
        y = pos.y;
    }
    /* Offset additional instances. Keep the whole title and client visible. */
    const int max_x = screen.width - width - 2;
    const int max_y = screen.height - BAR - TITLE - height - 4;
    x = clamp(x, 2, max_x);
    y = clamp(y, 2, max_y);
    for (int attempt = 0; attempt < WINDOWS; ++attempt) {
        int found = 0;
        for (int j = 0; j < WINDOWS; ++j) {
            if (j != id && windows[j].open && windows[j].x == x && windows[j].y == y) {
                found = 1;
                break;
            }
        }
        if (!found) {
            break;
        }
        x = x + 32 <= max_x ? x + 32 : 2;
        y = y + 32 <= max_y ? y + 32 : 2;
    }
    w->x = x;
    w->y = y;
}

static int allocate_window(int id, struct window *w, uint32_t width,
        uint32_t height, uint32_t flags) {
    if (w->open || w->closing) {
        return SCENE_EBUSY;
    }
    const uint32_t combined = WINDOW_CONTROLS | WINDOW_DRAG_SOURCE;
    if (width < 192 || height < 64 || width > (uint32_t)(screen.width - 4) ||
        height > (uint32_t)(screen.height - TITLE - BAR - 6) ||
        (flags & ~(WINDOW_ACCEPT_TEXT | WINDOW_CLIPBOARD | WINDOW_DRAG_SOURCE |
                   WINDOW_DROP_TARGET | WINDOW_PASTE_FILE | WINDOW_THEMED | WINDOW_RESIZABLE |
                   WINDOW_SELECTABLE | WINDOW_ZOOMABLE | WINDOW_CONTROLS | WINDOW_ITEM_VIEW | WINDOW_DOCUMENT)) ||
        ((flags & WINDOW_SELECTABLE) && (!(flags & WINDOW_CLIPBOARD) || (flags & WINDOW_DRAG_SOURCE))) ||
        ((flags & WINDOW_CONTROLS) && (flags & WINDOW_SELECTABLE)) ||
        (((flags & WINDOW_ITEM_VIEW) != 0) != ((flags & combined) == combined)) ||
        ((flags & WINDOW_PASTE_FILE) && !(flags & WINDOW_CLIPBOARD))) {
        return SCENE_EINVAL;
    }
    struct surface client = canvas_at(0, (int)width, (int)height, screen.scale);
    const size_t area = (size_t)client.stride * (size_t)client.rows;
    uint32_t *buffer = client_buffer(area);
    if (!buffer) {
        return SCENE_ENOMEM;
    }
    w->capacity = area;
    client.pixels = buffer;
    w->client = client;
    w->staging = buffer + area;
    w->open = 1;
    w->accepts_text = (flags & WINDOW_ACCEPT_TEXT) != 0;
    w->clipboard = (flags & WINDOW_CLIPBOARD) != 0;
    w->drag_source = (flags & WINDOW_DRAG_SOURCE) != 0;
    w->drop_target = (flags & WINDOW_DROP_TARGET) != 0;
    w->paste_file = (flags & WINDOW_PASTE_FILE) != 0;
    w->themed = (flags & WINDOW_THEMED) != 0;
    w->selectable = (flags & WINDOW_SELECTABLE) != 0;
    w->zoomable = (flags & WINDOW_ZOOMABLE) != 0;
    w->controls = (flags & WINDOW_CONTROLS) != 0;
    w->item_view = (flags & WINDOW_ITEM_VIEW) != 0;
    w->document = (flags & WINDOW_DOCUMENT) != 0;
    w->theme = window_theme;
    w->pending_top = 0;
    w->pending_end = (int)height;
    place(id, w);
    struct surface stage = w->client;
    stage.pixels = w->staging;
    box(stage, 0, 0, stage.width, stage.height, 0xff102536);
    return 0;
}

static struct window_packet *append(struct window *w, uint32_t operation) {
    struct window_packet *packet = &w->events[(w->head + w->count) % QUEUE];
    *packet = (struct window_packet){.operation = operation};
    ++w->count;
    return packet;
}

void register_window(int id, const struct window_packet *p) {
    struct window *w = &windows[id];
    if (p->operation == WINDOW_OPEN) {
        const struct application *app = &applications[w->app];
        if (!w->open && !w->closing) {
            if ((p->key & (WINDOW_RESIZABLE | WINDOW_SELECTABLE | WINDOW_ZOOMABLE |
                    WINDOW_CONTROLS | WINDOW_ITEM_VIEW | WINDOW_DOCUMENT)) ||
                    allocate_window(id, w, app->legacy_width, app->legacy_height, p->key)) {
                request_close(id);
            } else if (w->overflow) {
                append(w, WINDOW_INPUT_LOST);
            }
        }
        return;
    }
    if (w->closing || w->count >= EVENT_LIMIT) {
        return;
    }
    const int resizable = (p->key & WINDOW_RESIZABLE) != 0;
    const int invalid = resizable ?
        p->y < 192 || p->color < 64 || p->y > p->width || p->color > p->height :
        p->y || p->color;
    const int error = p->x != WINDOW_PROTOCOL || invalid ? SCENE_EINVAL :
        allocate_window(id, w, p->width, p->height, p->key);
    if (!error && resizable) {
        w->min_width = (int)p->y;
        w->min_height = (int)p->color;
    }
    struct window_packet *reply = append(w, WINDOW_REGISTERED);
    reply->x = WINDOW_PROTOCOL;
    reply->key = (uint32_t)error;
    reply->color = w->themed ? w->theme : 0;
    reply->width = (uint32_t)w->client.width;
    reply->height = (uint32_t)w->client.height;
    if (!error && w->overflow) {
        append(w, WINDOW_INPUT_LOST);
    }
}

/* Caller preflights queue space before changing any dimensions. Include
 * minimized windows so a restored client never gets stale input geometry. */
void notify_resize(struct window *w) {
    if (!++w->generation) {
        ++w->generation;
    }
    struct window_packet *p = append(w, WINDOW_RESIZE);
    p->width = (uint32_t)w->client.width;
    p->height = (uint32_t)w->client.height;
    p->key = w->awaiting = w->generation;
    w->pending_top = w->client.height;
    w->pending_end = 0;
}

void resize_ack(struct window *w, const struct window_packet *p) {
    if (p->operation == WINDOW_RESIZE_ACK && p->key == w->awaiting &&
            p->width == (uint32_t)w->client.width && p->height == (uint32_t)w->client.height) {
        w->awaiting = 0;
    }
}

/* Keep the gap ordered behind all accepted input, or behind the first
 * registration acknowledgement if focus changed during startup. */
void window_input_lost(int id) {
    if (id < 0 || id >= WINDOWS) {
        return;
    }
    struct window *w = &windows[id];
    if (!w->pid || w->closing || w->overflow) {
        return;
    }
    w->overflow = 1;
    if (w->item_view) {
        drag_forget_click();
    }
    if (w->open) {
        append(w, WINDOW_INPUT_LOST);
    }
    if (focus == id) {
        control_cancel();
        selection_cancel();
        cancel_composition();
    }
    redraw = 1;
}

struct window_packet *enqueue(int id, uint32_t operation, uint32_t key, int x, int y) {
    if (id < 0 || id >= WINDOWS) {
        return 0;
    }
    struct window *w = &windows[id];
    if (!w->ready || w->minimized || w->closing || w->overflow) {
        return 0;
    }
    if (w->count >= EVENT_LIMIT) {
        window_input_lost(id);
        return 0;
    }
    struct window_packet *event = append(w, operation);
    event->key = key;
    event->x = (uint32_t)x;
    event->y = (uint32_t)y;
    return event;
}

void request_close(int id) {
    if (id < 0 || id >= WINDOWS || !windows[id].pid || windows[id].closing) {
        return;
    }
    struct window *w = &windows[id];
    if (w->ready && w->document) {
        /* Route this behind edits already accepted, including a pending
         * pointer release. A lost input stream must never force a discard. */
        activate(id);
        control_cancel();
        selection_cancel();
        cancel_composition();
        enqueue(id, WINDOW_CLOSE_REQUEST, 0, 0, 0);
        return;
    }
    /* The last queue entry is always reserved for close. Do not let focus
     * pass through a still-visible window while the client drains output. */
    w->closing = 1;
    append(w, WINDOW_CLOSE);
    minimize(id);
}

void service(int id) {
    struct window *w = &windows[id];
    if (w->pid == 0) {
        return;
    }
    struct scene_exit_status status;
    if (scene_call(SCENE_SYS_TRY_WAIT, w->pid, (uintptr_t)&status, 0, 0) > 0) {
        if (w->open) {
            positions[w->app] = (struct position){1, w->maximized || w->snapped ? w->restore.x : w->x,
                w->maximized || w->snapped ? w->restore.y : w->y};
            if (scene_unmap(w->client.pixels) < 0 ||
                (w->layer.pixels && scene_unmap(w->layer.pixels) < 0)) {
                _Exit(9);
            }
        }
        remove_from_stack(id);
        if (drag == id) {
            cancel_drag();
        }
        if (focus == id) {
            selection_cancel();
            restore_focus();
        }
        redraw = 1;
        if (status.fault || status.code) {
            puts("Desktop client abnormal exit");
        } else {
            char report[SCENE_NAME_MAX] = "Desktop reaped ";
            const char *name = applications[w->app].path + 5;
            memcpy(report + 15, name, strlen(name) + 1U);
            puts(report);
        }
        *w = (struct window){0};
        restore_caches();
        return;
    }
    if (w->ready && !w->closing && w->themed && w->theme != window_theme &&
            w->count < EVENT_LIMIT) {
        append(w, WINDOW_THEME)->key = window_theme;
        w->theme = window_theme;
    }
    if (w->app == APP_SETTINGS) {
        preferences_sync(id);
    }
    while (w->count && send_message(w->pid, &w->events[w->head],
            sizeof(struct window_packet), 0) > 0) {
        w->head = (w->head + 1) % QUEUE;
        --w->count;
    }
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
static int registration_reply(struct window_packet p, uint32_t error) {
    struct window *w = windows;
    register_window(0, &p);
    const struct window_packet *reply = &w->events[w->head];
    if (!w->count || reply->operation != WINDOW_REGISTERED ||
        reply->x != WINDOW_PROTOCOL || reply->key != error) {
        return 0;
    }
    --w->count;
    w->head = (w->head + 1) % QUEUE;
    return 1;
}

int windows_test(void) {
    struct window *w = windows;
    *w = (struct window){.pid = 23, .head = QUEUE - 3};
    struct window_packet p = {.operation = WINDOW_REGISTER, .width = 192, .height = 64};
    if (window_from_pid(23) != 0 || window_from_pid(0) != -1 || window_from_pid(24) != -1 ||
        !registration_reply(p, SCENE_EINVAL)) {
        return 0;
    }
    p.x = WINDOW_PROTOCOL;
    p.width = UINT32_MAX;
    if (!registration_reply(p, SCENE_EINVAL)) {
        return 0;
    }
    p.width = 192;
    p.key = ~WINDOW_ACCEPT_TEXT;
    if (!registration_reply(p, SCENE_EINVAL) || w->open || w->staging || w->client.pixels) {
        return 0;
    }
    p.key = WINDOW_SELECTABLE;
    if (!registration_reply(p, SCENE_EINVAL)) {
        return 0;
    }
    p.key |= WINDOW_DRAG_SOURCE | WINDOW_CLIPBOARD;
    if (!registration_reply(p, SCENE_EINVAL)) {
        return 0;
    }
    p.key = WINDOW_CONTROLS | WINDOW_DRAG_SOURCE;
    if (!registration_reply(p, SCENE_EINVAL)) {
        return 0;
    }
    p.key = WINDOW_CONTROLS | WINDOW_ITEM_VIEW;
    if (!registration_reply(p, SCENE_EINVAL)) {
        return 0;
    }
    p.key = WINDOW_RESIZABLE;
    p.y = 193;
    p.color = 64;
    if (!registration_reply(p, SCENE_EINVAL)) {
        return 0;
    }
    p.y = 192;
    if (!registration_reply(p, 0) || w->min_width != 192 || w->min_height != 64) {
        return 0;
    }
    w->ready = 1;
    w->client.pixels[0] = 0xff123456U;
    w->staging[0] = 0xff654321U;
    if (!resize_window(0, (struct bounds){2, 2, 240, 80}) || w->count != 1 ||
        w->client.pixels[0] != 0xff123456U || w->staging[0] != 0xff123456U) {
        return 0;
    }
    struct window_packet ack = w->events[w->head];
    if (ack.operation != WINDOW_RESIZE || ack.width != 240 || ack.height != 80 || !ack.key ||
        !resize_window(0, (struct bounds){-1, -1, 1, 1}) || w->count != 2 ||
        w->client.width != 192 || w->client.height != 64 || w->x != 2 || w->y != 2) {
        return 0;
    }
    ack.operation = WINDOW_RESIZE_ACK;
    resize_ack(w, &ack);
    if (!w->awaiting) {
        return 0;
    }
    ack = w->events[(w->head + 1) % QUEUE];
    ack.operation = WINDOW_RESIZE_ACK;
    ++ack.width;
    resize_ack(w, &ack);
    if (!w->awaiting) {
        return 0;
    }
    --ack.width;
    resize_ack(w, &ack);
    w->count = EVENT_LIMIT;
    if (w->awaiting || resize_window(0, (struct bounds){4, 4, 256, 80}) ||
        w->x != 2 || w->client.width != 192 || scene_unmap(w->client.pixels) < 0) {
        return 0;
    }
    *w = (struct window){.pid = 23, .head = QUEUE - 3};
    p.y = p.color = 0;
    p.key = WINDOW_ACCEPT_TEXT;
    window_input_lost(0);
    if (w->count || !registration_reply(p, 0) || !w->open || !w->accepts_text ||
        w->client.width != 192 || w->client.height != 64 || w->count != 1 ||
        w->events[w->head].operation != WINDOW_INPUT_LOST) {
        return 0;
    }
    w->overflow = 0;
    w->count = 0;
    uint32_t *original = w->client.pixels;
    if (!registration_reply(p, SCENE_EBUSY) || w->client.pixels != original ||
        scene_unmap(original) < 0) {
        return 0;
    }
    *w = (struct window){.pid = 24, .head = QUEUE - 3};
    register_window(0, &(struct window_packet){.operation = WINDOW_OPEN});
    if (!w->open || w->count || w->client.width != TERMINAL_W || w->client.height != TERMINAL_H) {
        return 0;
    }
    w->ready = 1;
    for (uint32_t i = 0; i < EVENT_LIMIT; ++i) {
        if (!enqueue(0, WINDOW_KEY, i, 0, 0)) {
            return 0;
        }
    }
    if (enqueue(0, WINDOW_INSERT, 0, 0, 0) || !w->overflow ||
        enqueue(0, WINDOW_KEY, '\n', 0, 0) || w->count != EVENT_LIMIT + 1) {
        return 0;
    }
    window_input_lost(0);
    request_close(0);
    request_close(0);
    if (w->count != QUEUE || !w->closing) {
        return 0;
    }
    for (int i = 0; i < QUEUE; ++i) {
        const struct window_packet *event = &w->events[(w->head + i) % QUEUE];
        if (i < EVENT_LIMIT ? event->operation != WINDOW_KEY || event->key != (uint32_t)i :
            event->operation != (i == EVENT_LIMIT ? WINDOW_INPUT_LOST : WINDOW_CLOSE)) {
            return 0;
        }
    }
    if (scene_unmap(w->client.pixels) < 0) {
        return 0;
    }
    *w = (struct window){0};
    return 1;
}
#endif
