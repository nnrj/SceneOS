#include "windows.h"

/* Only the process that received the initial press may track a drag.
 * Clip positions outside the client to its boundary. Keep release ordered
 * after the latest motion, without filling a slow client's event queue. */
static uint64_t owner, previous_owner, previous_time;
static int previous_x, previous_y;
static uint32_t clicks;

int selection_active(void) {
    return owner != 0;
}

void selection_cancel(void) {
    previous_owner = 0;
    if (owner) {
        const int id = window_from_pid(owner);
        owner = 0;
        if (id >= 0) {
            enqueue(id, WINDOW_SELECT, WINDOW_SELECT_CANCEL, 0, 0);
        }
    }
}

void selection_begin(int id, int x, int y) {
    if (owner) {
        selection_cancel();
    }
    struct window_packet *p = enqueue(id, WINDOW_SELECT, WINDOW_SELECT_START, x, y);
    if (!p) {
        return;
    }
    const uint64_t now = now_ns();
    owner = windows[id].pid;
    if (previous_owner == owner && now - previous_time <= UINT64_C(500000000) &&
            x >= previous_x - 4 && x <= previous_x + 4 &&
            y >= previous_y - 4 && y <= previous_y + 4) {
        clicks = clicks % 3U + 1U;
    } else {
        clicks = 1;
    }
    p->width = clicks;
    previous_time = now;
    previous_owner = owner;
    previous_x = x;
    previous_y = y;
}

int selection_pointer(const struct scene_event *event) {
    if (!owner) {
        return 0;
    }
    const int id = window_from_pid(owner);
    if (id < 0 || id != focus || (event->buttons & ~SCENE_BUTTON_LEFT)) {
        selection_cancel();
        return 1;
    }
    struct window *w = &windows[id];
    const int scale = screen.scale;
    const int px = pointer_x - scaled(w->x, scale);
    const int py = pointer_y - scaled(w->y, scale) - scaled(TITLE, scale);
    const int x = clamp(px * 100 / scale, 0, w->client.width - 1);
    const int y = clamp(py * 100 / scale, 0, w->client.height - 1);
    if (x < previous_x - 4 || x > previous_x + 4 || y < previous_y - 4 || y > previous_y + 4) {
        previous_owner = 0;
    }
    const int held = (event->buttons & SCENE_BUTTON_LEFT) != 0;
    const uint32_t action = held ? WINDOW_SELECT_UPDATE : WINDOW_SELECT_END;
    if (!held) {
        owner = 0;
    }
    if (w->count) {
        struct window_packet *tail = &w->events[(w->head + w->count - 1) % QUEUE];
        if (tail->operation == WINDOW_SELECT && tail->key == WINDOW_SELECT_UPDATE) {
            tail->key = action;
            tail->x = (uint32_t)x;
            tail->y = (uint32_t)y;
            return 1;
        }
    }
    enqueue(id, WINDOW_SELECT, action, x, y);
    return 1;
}
