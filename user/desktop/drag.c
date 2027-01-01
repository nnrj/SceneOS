#include "windows.h"
#include <clipboard.h>

/* Bind both ends to live processes. Hit test in desktop coordinates and
 * never pass through an occluding window to one underneath. */
static struct {
    uint64_t source, target, deadline, revision;
    int start_x, start_y;
    int x, y;
    uint32_t token;
    int complete;
    struct transfer path;
} pending;
static uint32_t serial;

/* A completed click can start a pair. A real drag, interrupted press or
 * input in a different surface must never count towards the next pair. */
static uint64_t clicked_pid, clicked_at;
static int clicked_x, clicked_y;

void drag_forget_click(void) {
    clicked_pid = 0;
}

static int receiver(int x, int y) {
    for (int i = window_count - 1; i >= 0; --i) {
        const int id = stacking[i];
        const struct window *w = &windows[id];
        int dx, dy;
        if (w->ready && !w->minimized && window_hit(w, x, y, &dx, &dy)) {
            return w->drop_target && !w->closing && !w->overflow && dy >= TITLE ? id : -1;
        }
    }
    return -1;
}

void drag_cancel(void) {
    drag_forget_click();
    if (pending.source) {
        if (pending.token) {
            redraw = 1;
        }
        memset(&pending, 0, sizeof(pending));
    }
}

static void drag_arm(int id, int x, int y);

void drag_click(int id, int x, int y) {
    struct window_packet *p = enqueue(id, WINDOW_CLICK, 0, x, y);
    if (!p) {
        drag_cancel();
        return;
    }
    if (windows[id].item_view) {
        if (windows[id].pid == clicked_pid && now_ns() - clicked_at <= UINT64_C(500000000) &&
                x >= clicked_x - 4 && x <= clicked_x + 4 &&
                y >= clicked_y - 4 && y <= clicked_y + 4) {
            p->width = WINDOW_DOUBLE_CLICK;
            drag_cancel();
            return;
        }
        p->width = 1;
    }
    drag_arm(id, x, y);
}

static void drag_arm(int id, int x, int y) {
    drag_cancel();
    if (windows[id].drag_source && !windows[id].overflow) {
        pending.source = windows[id].pid;
        pending.start_x = x;
        pending.start_y = y;
    }
}

int drag_badge(int x, int y) {
    if (!pending.token) {
        return 0;
    }
    return receiver(x, y) >= 0 ? 1 : -1;
}

int drag_waiting(void) {
    return pending.target != 0;
}

static int source_id(void) {
    const int id = window_from_pid(pending.source);
    return id >= 0 && id == focus && !windows[id].closing && !windows[id].minimized &&
        !windows[id].overflow ? id : -1;
}

void send_drop(int id, const struct transfer *path, uint64_t revision, uint32_t x, uint32_t y) {
    const uint32_t total = path->total;
    const int packets = 1 + (int)((total + CLIPBOARD_CHUNK - 1U) / CLIPBOARD_CHUNK);
    if (windows[id].count + packets > EVENT_LIMIT) {
        window_input_lost(id);
        return;
    }
    struct window_packet *p = enqueue(id, WINDOW_DROP, path->token, 0, 0);
    if (!p) {
        return;
    }
    p->x = x;
    p->y = y;
    p->width = (uint32_t)(revision >> 32U);
    p->height = (uint32_t)revision;
    uint32_t offset = 0;
    while (offset < total) {
        p = enqueue(id, WINDOW_DROP_DATA, path->token, 0, 0);
        offset = transfer_chunk(p, path->text, total, offset);
    }
}

static void deliver(void) {
    const int id = receiver(pending.x, pending.y);
    if (source_id() >= 0 && id >= 0 && pending.target == windows[id].pid) {
        int x, y;
        if (window_hit(&windows[id], pending.x, pending.y, &x, &y)) {
            activate(id);
            send_drop(id, &pending.path, pending.revision, (uint32_t)x, (uint32_t)(y - TITLE));
        }
    }
    drag_cancel();
}

void drag_receive(uint64_t sender, const struct window_packet *p) {
    if (!pending.token || pending.source != sender || pending.token != p->key || pending.complete) {
        return;
    }
    const uint64_t revision = ((uint64_t)p->y << 32U) | p->color;
    if (source_id() < 0 || now_ns() >= pending.deadline || revision > INT64_MAX ||
        p->width >= SCENE_PATH_CAP || p->x != pending.path.used ||
        (p->x && pending.revision != revision)) {
        drag_cancel();
        return;
    }
    pending.revision = revision;
    struct window_packet data = *p;
    data.y = data.color = 0;
    const int result = transfer_append(&pending.path, &data);
    if (result < 0 || (result && pending.path.text[0] != '/')) {
        drag_cancel();
    } else if (result) {
        pending.complete = 1;
        if (pending.target) {
            deliver();
        }
    }
}

void drag_service(void) {
    if (pending.source && (source_id() < 0 ||
        (pending.token && !pending.complete && now_ns() >= pending.deadline) ||
        (pending.target && window_from_pid(pending.target) < 0))) {
        drag_cancel();
    }
}

int drag_pointer(int x, int y, const struct scene_event *event) {
    if (!pending.source) {
        return 0;
    }
    const int id = source_id();
    if (id < 0 || event->buttons & ~SCENE_BUTTON_LEFT || event->wheel || event->horizontal) {
        drag_cancel();
        return 0;
    }
    if (!pending.token) {
        const struct window *w = &windows[id];
        int dx, dy;
        if (window_hit(w, x, y, &dx, &dy) && dx > pending.start_x - 5 && dx < pending.start_x + 5 &&
                dy > TITLE + pending.start_y - 5 && dy < TITLE + pending.start_y + 5) {
            if (!(event->buttons & SCENE_BUTTON_LEFT)) {
                clicked_x = pending.start_x;
                clicked_y = pending.start_y;
                drag_cancel();
                if (w->item_view && (event->changed & SCENE_BUTTON_LEFT)) {
                    clicked_pid = w->pid;
                    clicked_at = now_ns();
                }
            }
            return 1;
        }
        if (!++serial) {
            ++serial;
        }
        pending.token = serial;
        pending.deadline = now_ns() + UINT64_C(2000000000);
        if (!enqueue(id, WINDOW_DRAG_REQUEST, serial, pending.start_x, pending.start_y)) {
            drag_cancel();
            return 1;
        }
    }
    if (!(event->buttons & SCENE_BUTTON_LEFT)) {
        const int target = receiver(x, y);
        if (target < 0 || !(event->changed & SCENE_BUTTON_LEFT)) {
            drag_cancel();
        } else {
            pending.x = x;
            pending.y = y;
            pending.target = windows[target].pid;
            if (pending.complete) {
                deliver();
            }
        }
    }
    return 1;
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
int drag_test(void) {
    const struct scene_event held = {.buttons = SCENE_BUTTON_LEFT};
    const struct scene_event release = {.changed = SCENE_BUTTON_LEFT};
    struct window *a = windows;
    struct window *b = windows + 1;
    *a = (struct window){.pid = 78, .ready = 1, .open = 1, .drag_source = 1,
        .client = {.width = 240, .height = 64}};
    *b = (struct window){.pid = 79, .ready = 1, .open = 1, .drop_target = 1, .x = 200,
        .client = {.width = 240, .height = 64}};
    activate(1);
    activate(0);
    a->item_view = 1;
    drag_click(0, 10, 10);
    drag_pointer(10, TITLE + 10, &release);
    drag_click(0, 14, 14);
    if (pending.source || a->count != 2 || a->events[0].width != 1 ||
            a->events[1].width != WINDOW_DOUBLE_CLICK) {
        return 0;
    }
    drag_click(0, 10, 10);
    drag_pointer(10, TITLE + 10, &release);
    drag_click(0, 15, 10);
    if (!pending.source || a->count != 4 || a->events[3].width != 1) {
        return 0;
    }
    drag_pointer(15, TITLE + 10, &release);
    clicked_at -= UINT64_C(500000001);
    drag_click(0, 15, 10);
    if (!pending.source || a->count != 5 || a->events[4].width != 1) {
        return 0;
    }
    a->item_view = a->count = 0;
    drag_arm(0, 10, 10);
    drag_pointer(13, TITLE + 13, &held);
    if (pending.token || a->count) {
        return 0;
    }
    drag_pointer(100, TITLE + 13, &held);
    if (!pending.token || a->count != 1 || drag_badge(230, 60) != -1 || drag_badge(250, 60) != 1) {
        return 0;
    }
    drag_pointer(250, 60, &release);
    struct window_packet p = {.operation = WINDOW_DRAG_DATA, .key = pending.token, .y = 3, .color = 4};
    char path[SCENE_PATH_CAP];
    memset(path, 'a', sizeof(path));
    path[0] = '/';
    memcpy(path + 95, "\xe4\xbd\xa0", 3);
    path[sizeof(path) - 1U] = 0;
    uint32_t offset = transfer_chunk(&p, path, sizeof(path) - 1U, 0);
    drag_receive(79, &p);
    if (!drag_waiting() || b->count) {
        return 0;
    }
    drag_receive(78, &p);
    while (offset < sizeof(path) - 1U) {
        if (!drag_waiting() || b->count) {
            return 0;
        }
        offset = transfer_chunk(&p, path, sizeof(path) - 1U, offset);
        drag_receive(78, &p);
    }
    struct file_drop drop = {0};
    for (int i = 0; i < b->count; ++i) {
        if (drop_receive(&drop, b->events + i) != (i == b->count - 1)) {
            return 0;
        }
    }
    if (drag_waiting() || focus != 1 || b->count != 12 ||
        strcmp(drop.path.text, path) || drop.x != 50 || drop.y != 60 - TITLE ||
        drop.revision != INT64_C(0x300000004) || drop_receive(&drop, b->events + 1) != -1) {
        return 0;
    }
    transfer_chunk(&p, "/a", 2, 0);
    activate(0);
    for (int i = 0; i < 4; ++i) {
        drag_arm(0, 10, 10);
        drag_pointer(250, 60, &release);
        p.key = pending.token;
        if (i == 0) {
            ++b->pid;
            drag_service();
        } else if (i == 1) {
            pending.deadline = 0;
            drag_service();
        } else if (i == 2) {
            p.x = 1;
            drag_receive(a->pid, &p);
            p.x = 0;
        } else {
            drag_cancel();
        }
        drag_receive(a->pid, &p);
        if (pending.source || b->count != 12 || focus) {
            return 0;
        }
    }
    b->count = EVENT_LIMIT - 1;
    drag_arm(0, 10, 10);
    drag_pointer(250, 60, &held);
    p.key = pending.token;
    drag_receive(a->pid, &p);
    drag_pointer(250, 60, &release);
    if (pending.source || !b->overflow || b->count != EVENT_LIMIT ||
        b->events[EVENT_LIMIT - 1].operation != WINDOW_INPUT_LOST) {
        return 0;
    }
    *a = *b = (struct window){0};
    focus = -1;
    window_count = 0;
    return 1;
}
#endif
