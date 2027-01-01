#include "windows.h"
#include "../automation/review.h"
#include <scene/keys.h>

#define WIDTH 600
#define HEIGHT 390
#define ARM_DELAY UINT64_C(350000000)

static struct review_message review;
static uint32_t choice;
static uint64_t drawn;
static int armed, control, pressed;
static struct history_reply history;
static int browsing;

int review_active(void) {
    return choice == REVIEW_PENDING || browsing;
}

static int history_read(uint64_t sequence) {
    const int64_t aid = service_pid(SCENE_SERVICE_AUTOMATION);
    struct scene_request r = {.size = sizeof(struct history_request)};
    const struct history_request query = {.sequence = sequence};
    memcpy(r.bytes, &query, sizeof(query));
    if (aid <= 0 || request_call((uint64_t)aid, &r, now_ns() + UINT64_C(500000000)) !=
            sizeof(history) || r.sender != (uint64_t)aid) {
        return 0;
    }
    memcpy(&history, r.bytes, sizeof(history));
    redraw = 1;
    return 1;
}

int history_open(void) {
    if (choice || !history_read(0)) {
        return 0;
    }
    cancel_composition();
    control_cancel();
    selection_cancel();
    drag_cancel();
    cancel_drag();
    menu = 0;
    browsing = 1;
    return 1;
}

static void reset(void) {
    if (review_active()) {
        redraw = 1;
    }
    choice = 0;
    browsing = 0;
    review.ticket = 0;
    drawn = 0;
    pressed = control = armed = 0;
}

static int application(const char *name) {
    for (int i = 0; i < app_count; ++i) {
        if (!strcmp(name, applications[i].name) && (!strcmp(name, "Calculator") ||
                !strcmp(name, "Counter") || !strcmp(name, "Files"))) {
            return i;
        }
    }
    return -1;
}

static void answer(const struct review_message *m, struct review_reply *reply, uint64_t token) {
    if (m->operation == REVIEW_LIST) {
        reply->status = REVIEW_COUNTS;
        for (int i = 0; i < WINDOWS; ++i) {
            if (windows[i].ready && !windows[i].closing) {
                if (windows[i].minimized) {
                    ++reply->minimized;
                } else {
                    ++reply->visible;
                }
            }
        }
        return;
    }
    if (!m->ticket || !m->caller || m->reserved) {
        return;
    }
    if (m->operation == REVIEW_SHOW_COPY || m->operation == REVIEW_SHOW_OPEN) {
        if (choice || browsing || m->deadline <= now_ns() || m->id[AI_ID_CAP - 1] ||
            m->first[AI_PATH_CAP - 1] || m->second[AI_PATH_CAP - 1] ||
            (m->operation == REVIEW_SHOW_OPEN && application(m->first) < 0)) {
            reply->status = REVIEW_BUSY;
            return;
        }
        cancel_composition();
        control_cancel();
        selection_cancel();
        drag_cancel();
        cancel_drag();
        menu = 0;
        review = *m;
        choice = REVIEW_PENDING;
        reply->status = choice;
        redraw = 1;
        return;
    }
    if (!choice || m->ticket != review.ticket || m->caller != review.caller) {
        return;
    }
    if (m->operation == REVIEW_CANCEL) {
        reset();
    } else if (m->operation == REVIEW_POLL) {
        reply->status = choice;
        if (choice == REVIEW_DENIED ||
            (choice == REVIEW_APPROVED && review.operation == REVIEW_SHOW_COPY)) {
            reset();
        }
    } else if (m->operation == REVIEW_START && choice == REVIEW_APPROVED &&
            review.operation == REVIEW_SHOW_OPEN) {
        const int app = application(review.first);
        const uint64_t deadline = review.deadline;
        reset();
        if (app >= 0 && now_ns() < deadline && request_peer(token) > 0) {
            const int id = launch(app);
            if (id >= 0) {
                reply->status = REVIEW_STARTED;
                reply->pid = windows[id].pid;
            }
        }
    }
}

void review_service(void) {
    if (choice && (now_ns() >= review.deadline || service_pid(SCENE_SERVICE_AUTOMATION) <= 0)) {
        reset();
    }
    struct scene_request r;
    const int n = request_next(&r, 0);
    if (n <= 0) {
        return;
    }
    struct review_reply reply = {.status = REVIEW_EXPIRED};
    if (n == sizeof(struct review_message) &&
        (int64_t)r.sender == service_pid(SCENE_SERVICE_AUTOMATION) &&
        request_peer(r.token) == (int64_t)r.sender) {
        struct review_message m;
        memcpy(&m, r.bytes, sizeof(m));
        answer(&m, &reply, r.token);
    }
    (void)request_reply(r.token, &reply, sizeof(reply));
}

static int x0(void) {
    return (screen.width - WIDTH) / 2;
}

static int y0(void) {
    return (screen.height - HEIGHT) / 2;
}

static void number(int x, int y, uint64_t value, uint32_t ink) {
    char digits[21] = {0};
    unsigned i = 20;
    do {
        digits[--i] = (char)('0' + value % 10U);
        value /= 10U;
    } while (value);
    label(screen, x, y, digits + i, 2, ink);
}

static void path(int x, int y, const char *value) {
    char line[45] = {0};
    const size_t n = strlen(value);
    memcpy(line, value, n < 44 ? n : 44);
    label(screen, x, y, line, 2, 0xff142e40);
    if (n > 44) {
        label(screen, x, y + 20, value + 44, 2, 0xff142e40);
    }
}

static void history_paint(int x, int y) {
    const uint32_t ink = 0xff142e40, teal = 0xff006a62;
    label(screen, x + 24, y + 20, "Automation log", 3, 0xffffffff);
    label(screen, x + 24, y + 344, "Up  Down  Home latest  Esc close", 2, ink);
    if (!history.sequence) {
        label(screen, x + 24, y + 100, "No requests this session", 2, ink);
        return;
    }
    label(screen, x + 24, y + 74, "Event", 2, teal);
    number(x + 108, y + 74, history.sequence, ink);
    label(screen, x + 325, y + 74, "PID", 2, teal);
    number(x + 377, y + 74, history.pid, ink);
    label(screen, x + 24, y + 100, "ID", 2, teal);
    label(screen, x + 72, y + 100, history.id, 2, ink);
    label(screen, x + 24, y + 126, history.action, 2, ink);
    label(screen, x + 325, y + 126, history.capability, 2, ink);
    label(screen, x + 24, y + 152, history.decision, 2, teal);
    label(screen, x + 180, y + 152, history.outcome, 2, ink);
    label(screen, x + 24, y + 178, history.delivered ? "Replied" : "Undelivered", 2, ink);
    label(screen, x + 180, y + 178, "Time ms", 2, teal);
    number(x + 288, y + 178, history.time / 1000000U, ink);
    box(screen, x + 24, y + 210, WIDTH - 48, 1, 0xffc3d3dc);
    path(x + 24, y + 225, history.first);
    path(x + 24, y + 276, history.second);
}

void review_paint(void) {
    const int x = x0(), y = y0();
    const uint32_t ink = 0xff142e40, teal = 0xff006a62, paper = 0xfff8fafb;
    const int copy = review.operation == REVIEW_SHOW_COPY;
    box(screen, 0, 0, screen.width, screen.height, 0xff0d2031);
    round_box(screen, x, y, WIDTH, HEIGHT, 16, paper);
    round_box(screen, x, y, WIDTH, 60, 16, 0xff184057);
    box(screen, x, y + 40, WIDTH, 20, 0xff184057);
    if (browsing) {
        history_paint(x, y);
        return;
    }
    label(screen, x + 24, y + 20, copy ? "Copy a file?" : "Open an app?", 3, 0xffffffff);
    label(screen, x + 450, y + 24, "SceneOS", 2, 0xff87e0cb);
    label(screen, x + 24, y + 76, "Caller PID", 2, ink);
    number(x + 170, y + 76, review.caller, ink);
    label(screen, x + 24, y + 104, "ID", 2, ink);
    label(screen, x + 72, y + 104, review.id, 2, ink);
    box(screen, x + 24, y + 135, WIDTH - 48, 1, 0xffc3d3dc);
    label(screen, x + 24, y + 150, copy ? "From" : "Application", 2, teal);
    path(x + 24, y + 175, review.first);
    if (copy) {
        label(screen, x + 24, y + 222, "New file", 2, teal);
        path(x + 24, y + 247, review.second);
        label(screen, x + 24, y + 294, "Bytes", 2, teal);
        number(x + 108, y + 294, review.bytes, ink);
        label(screen, x + 367, y + 294, "No replacement", 2, teal);
    } else {
        label(screen, x + 24, y + 235, "Start one new window.", 2, ink);
    }
    round_box(screen, x + 24, y + 328, 192, 42, 8, 0xffdbe6eb);
    label(screen, x + 54, y + 341, "Deny  Esc", 2, ink);
    round_box(screen, x + 312, y + 328, 264, 42, 8, armed ? teal : 0xff56727b);
    label(screen, x + 336, y + 341, armed ? "Allow  Ctrl+Enter" : "Review request", 2, 0xffffffff);
}

void review_presented(void) {
    if (!browsing && !drawn) {
        drawn = now_ns();
    }
}

/* Arm only after the complete frame is visible and the input queue has
 * drained. Held keys, repeated Enter and a pre-existing press cannot approve. */
void review_idle(void) {
    if (choice == REVIEW_PENDING && !armed && drawn && now_ns() >= drawn + ARM_DELAY) {
        armed = 1;
        redraw = 1;
    }
}

static void decide(int yes) {
    choice = yes ? REVIEW_APPROVED : REVIEW_DENIED;
    redraw = 1;
}

void review_input(const struct scene_raw_event *raw) {
    const struct scene_event *e = &raw->event;
    if (browsing) {
        if (raw->flags & SCENE_RAW_GAP) {
            reset();
        } else if (e->type == SCENE_EVENT_KEYCODE && (raw->flags & SCENE_RAW_PRESSED) &&
                !(raw->flags & SCENE_RAW_REPEAT)) {
            if (e->key == SCENE_KEY_ESCAPE || e->key == SCENE_KEY_F10) {
                reset();
            } else if (e->key == SCENE_KEY_UP && history.sequence > history.oldest) {
                (void)history_read(history.sequence - 1);
            } else if (e->key == SCENE_KEY_DOWN && history.sequence < history.newest) {
                (void)history_read(history.sequence + 1);
            } else if (e->key == SCENE_KEY_HOME) {
                (void)history_read(0);
            }
        }
        return;
    }
    if ((raw->flags & SCENE_RAW_GAP) || now_ns() >= review.deadline) {
        decide(0);
        return;
    }
    if (e->type == SCENE_EVENT_KEYCODE) {
        const int down = !!(raw->flags & SCENE_RAW_PRESSED);
        if (raw->flags & SCENE_RAW_REPEAT) {
            return;
        }
        if (e->key == SCENE_KEY_LEFT_CONTROL || e->key == SCENE_KEY_RIGHT_CONTROL) {
            control = down && armed;
        } else if (down && e->key == SCENE_KEY_ESCAPE) {
            decide(0);
        } else if (down && armed && control && e->key == SCENE_KEY_ENTER &&
            (e->modifiers & SCENE_KEY_MODIFIER_CONTROL)) {
            decide(1);
        }
        return;
    }
    if (!(e->changed & SCENE_BUTTON_LEFT)) {
        return;
    }
    const int x = mx - x0(), y = my - y0();
    const int hit = y < 328 || y >= 370 ? 0 : x >= 24 && x < 216 ? 1 :
        armed && x >= 312 && x < 576 ? 2 : 0;
    if (e->buttons & SCENE_BUTTON_LEFT) {
        pressed = hit;
    } else {
        if (hit && hit == pressed) {
            decide(hit == 2);
        }
        pressed = 0;
    }
}
