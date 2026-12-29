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

static int receiver(int x, int y) {
    for (int i = window_count - 1; i >= 0; --i) {
        const int id = stacking[i];
        const struct window *w = &windows[id];
        const int dx = x - w->x;
        const int dy = y - w->y;
        if (w->ready && !w->minimized && dx >= 0 && dx < w->client.width &&
            dy >= 0 && dy < w->client.height + TITLE) {
            return w->drop_target && !w->closing && !w->overflow && dy >= TITLE ? id : -1;
        }
    }
    return -1;
}

void drag_cancel(void) {
    if (pending.source) {
        if (pending.token) {
            redraw = 1;
        }
        memset(&pending, 0, sizeof(pending));
    }
}

void drag_arm(int id, int x, int y) {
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
        struct window *w = &windows[id];
        activate(id);
        send_drop(id, &pending.path, pending.revision, (uint32_t)(pending.x - w->x),
            (uint32_t)(pending.y - w->y - TITLE));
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
        const int dx = x - w->x - pending.start_x;
        const int dy = y - w->y - TITLE - pending.start_y;
        if (dx > -5 && dx < 5 && dy > -5 && dy < 5) {
            if (!(event->buttons & SCENE_BUTTON_LEFT)) {
                drag_cancel();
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
