#include "windows.h"

/* Hover and capture belong to processes, not array slots. At most one
 * pointer owns a press. A keyboard action or a lost release cancels it. */
static uint64_t hover, owner;

int control_active(void) {
    return owner != 0;
}

static int notify(int id, unsigned kind, int x, int y) {
    if (id < 0) {
        return 0;
    }
    struct window *w = &windows[id];
    if (w->count && kind == WINDOW_CONTROL_MOVE) {
        struct window_packet *tail = &w->events[(w->head + w->count - 1) % QUEUE];
        if (tail->operation == WINDOW_CONTROL && tail->key == WINDOW_CONTROL_MOVE) {
            tail->x = (uint32_t)x;
            tail->y = (uint32_t)y;
            return 1;
        }
    }
    /* Optional motion must not consume the last slot for release. */
    if (kind == WINDOW_CONTROL_MOVE && w->count >= EVENT_LIMIT - 1) {
        return 0;
    }
    return enqueue(id, WINDOW_CONTROL, kind, x, y) != 0;
}

void control_cancel(void) {
    if (hover) {
        const int id = window_from_pid(hover);
        owner = hover = 0;
        notify(id, WINDOW_CONTROL_CANCEL, -1, -1);
    }
}

static void target(uint64_t pid) {
    if (hover != pid) {
        control_cancel();
        hover = pid;
    }
}

void control_begin(int id, int x, int y) {
    target(windows[id].pid);
    if (notify(id, WINDOW_CONTROL_DOWN, x, y)) {
        owner = hover;
    }
}

void control_hover(int id, int x, int y) {
    if (owner) {
        return;
    }
    target(windows[id].pid);
    notify(id, WINDOW_CONTROL_MOVE, x, y);
}

int control_pointer(const struct scene_event *event) {
    if (!owner) {
        return 0;
    }
    const int id = window_from_pid(owner);
    if (id < 0 || id != focus || (event->buttons & ~SCENE_BUTTON_LEFT)) {
        control_cancel();
        return 1;
    }
    const struct window *w = &windows[id];
    int x, y;
    if (!window_hit(w, pointer_x, pointer_y, &x, &y) || y < TITLE || resize_edge(w, x, y)) {
        x = y = -1;
    } else {
        y -= TITLE;
    }
    if (event->buttons & SCENE_BUTTON_LEFT) {
        notify(id, WINDOW_CONTROL_MOVE, x, y);
    } else if (event->changed & SCENE_BUTTON_LEFT) {
        owner = 0;
        notify(id, WINDOW_CONTROL_UP, x, y);
        if (x < 0) {
            hover = 0;
        }
    } else {
        control_cancel();
    }
    return 1;
}
