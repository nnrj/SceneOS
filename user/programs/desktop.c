#include <draw.h>
#include <pinyin.h>
#include <scene/keymap.h>
#include <window.h>

#define MAX_WIDTH 1280
#define MAX_HEIGHT 800
#define TITLE 38
#define BAR 58
#define TERMINAL 0
#define COUNTER 1
#define WINDOWS 2
#define QUEUE 64

struct window {
    struct surface client;
    uint32_t *staging;
    int pending_top, pending_end;
    const char *name;
    const char *path;
    int x, y;
    uint64_t pid;
    int open, ready, minimized, accepts_text;
    struct window_packet events[QUEUE];
    int head, count;
};

static uint32_t *pixels;
static uint32_t *background;
static struct window windows[WINDOWS] = {
    {.client = {0, TERMINAL_W, TERMINAL_H},
        .name = "Terminal", .path = "/bin/terminal"},
    {.client = {0, COUNTER_W, COUNTER_H},
        .name = "Counter", .path = "/bin/counter"}
};
static struct surface screen;
static int focus;
static int mx, my;
static int drag = -1;
static int drag_x, drag_y;
static int redraw;
static int dirty = -1;
static int dirty_top, dirty_end;
static int ready;
static struct scene_composition composition = {.layout = SCENE_KEYBOARD_LAYOUT_US};
static struct pinyin ime;
static int ime_dirty;
static uint64_t last_drop_count;

static void cancel_composition(void) {
    if (ime.length) {
        pinyin_cancel(&ime);
        redraw = 1;
    }
    if (composition.accent != 0) {
        composition.accent = 0;
        redraw = 1;
    }
}

static int clamp(int value, int lo, int hi) {
    return value < lo ? lo : (value > hi ? hi : value);
}

static void present(struct surface src, int x, int y, int w, int h, int dest_x, int dest_y) {
    if (w <= 0 || h <= 0) {
        return;
    }
    struct scene_blit area = {
        .pixels = (uintptr_t)(src.pixels + y * src.width + x),
        .stride = (uint32_t)src.width, .x = (uint32_t)dest_x, .y = (uint32_t)dest_y,
        .width = (uint32_t)w, .height = (uint32_t)h
    };
    if (scene_call(SCENE_SYS_PRESENT, (uintptr_t)&area, 0, 0, 0) != 0) {
        _Exit(8);
    }
}

static void restore_cursor(void) {
    present(screen, mx, my, clamp(screen.width - mx, 0, 16),
        clamp(screen.height - my, 0, 24), mx, my);
}

static void paint_cursor(void) {
    uint32_t cursor[16 * 24];
    const int w = clamp(screen.width - mx, 0, 16);
    const int h = clamp(screen.height - my, 0, 24);
    struct surface overlay = {cursor, w, h};
    for (int j = 0; j < h; ++j) {
        memcpy(cursor + j * w, screen.pixels + (my + j) * screen.width + mx,
            (size_t)w * sizeof(uint32_t));
    }
    pointer(overlay, 0, 0);
    present(overlay, 0, 0, w, h, mx, my);
}

static void client(struct window *window, int top, int end) {
    const struct surface src = window->client;
    for (int y = top; y < end; ++y) {
        memcpy(screen.pixels + (y + window->y + TITLE) * screen.width + window->x,
            src.pixels + y * src.width, (size_t)src.width * sizeof(uint32_t));
    }
}

static void frame(int id) {
    struct window *win = &windows[id];
    if (!win->ready || win->minimized) {
        return;
    }
    const int w = win->client.width;
    const int h = win->client.height + TITLE;
    const int x = win->x;
    const int y = win->y;
    for (int i = 10; i > 0; i -= 2) {
        round_box(screen, x - i, y - i + 6, w + 2 * i, h + 2 * i, 9 + i, 0x18031c34);
    }
    round_box(screen, x - 2, y - 2, w + 4, h + 6, 9,
        focus == id ? 0xff92e4d6 : 0xff8ba6ae);
    round_box(screen, x, y, w, h + 2, 8, focus == id ? 0xfff1f7f4 : 0xffd9e5e6);
    round_box(screen, x + 13, y + 10, 19, 18, 4, id == TERMINAL ? 0xff176b70 : 0xffc35332);
    label(screen, x + 17, y + 15, id == TERMINAL ? ">_" : "+1", 1, 0xffffffff);
    label(screen, x + 44, y + 12, win->name, 2, 0xff152e40);
    box(screen, x + w - 68, y + 22, 14, 2, 0xff365161);
    for (int i = 0; i < 12; ++i) {
        box(screen, x + w - 28 + i, y + 13 + i, 2, 2, 0xff365161);
        box(screen, x + w - 28 + i, y + 24 - i, 2, 2, 0xff365161);
    }
    client(win, 0, win->client.height);
}

static void panel(void) {
    const int y = screen.height - BAR;
    box(screen, 0, y, screen.width, BAR, 0xf5091d2e);
    box(screen, 0, y, screen.width, 1, 0x80547b8e);
    for (int i = 0; i < 3; ++i) {
        box(screen, 20 + i * 7, y + 19 - i * 3, 5, 19, 0xff7fe5c4);
    }
    label(screen, 54, y + 22, "SceneOS", 2, 0xfff2f9fa);
    for (int id = 0; id < WINDOWS; ++id) {
        const int x = 164 + id * 158;
        const int active = focus == id && windows[id].ready && !windows[id].minimized;
        round_box(screen, x, y + 9, 148, 40, 8, active ? 0xff295064 : 0xff183448);
        box(screen, x + 13, y + 23, 10, 11, id == TERMINAL ? 0xff62d7bd : 0xfffa8c62);
        label(screen, x + 34, y + 22, windows[id].name, 2, 0xffeaf3f3);
        if (windows[id].pid != 0) {
            box(screen, x + 50, y + 46, 48, 3, active ? 0xff7fe5c4 : 0xff7095a7);
        }
    }
    const char *layout = ime.enabled ? "PIN" :
        composition.layout == SCENE_KEYBOARD_LAYOUT_US ? "US" :
        composition.layout == SCENE_KEYBOARD_LAYOUT_INTL ? "INTL" : "DE";
    const int lx = screen.width - 136;
    round_box(screen, lx, y + 10, 116, 38, 8, 0xff183448);
    label(screen, lx + 10, y + 23, "F8", 1, 0xffabc9d5);
    label(screen, lx + 34, y + 22, layout, 2, 0xffeaf3f3);
    if (composition.accent) {
        char preview[2] = {(char)(composition.accent == 0xb4 ? 0x27 : composition.accent), 0};
        label(screen, lx + 92, y + 22, preview, 2, 0xff7fe5c4);
    }
    if (screen.width >= 760) {
        label(screen, lx - 122, y + 22, "F9 Pinyin", 2, 0xffabc9d5);
    }
    if (screen.width >= 928) {
        label(screen, lx - 288, y + 22, "Tab  switch", 2, 0xffabc9d5);
    }
    pinyin_panel(&ime, screen, y - 8);
}

static void compose(void) {
    if (!redraw && dirty == -1 && ime_dirty && ime.length) {
        const int x = (screen.width - IME_PANEL_WIDTH) / 2;
        const int y = screen.height - BAR - 8 - IME_PANEL_HEIGHT;
        pinyin_panel(&ime, screen, y + IME_PANEL_HEIGHT);
        present(screen, x, y, IME_PANEL_WIDTH, IME_PANEL_HEIGHT, x, y);
    } else if (!redraw && !ime.length && dirty == focus && dirty >= 0 && !windows[dirty].minimized) {
        struct window *w = &windows[dirty];
        client(w, dirty_top, dirty_end);
        const int y = w->y + TITLE + dirty_top;
        present(screen, w->x, y, w->client.width, dirty_end - dirty_top, w->x, y);
    } else {
        memcpy(pixels, background, (size_t)screen.width * (size_t)screen.height * sizeof(uint32_t));
        frame(focus == 0 ? 1 : 0);
        frame(focus);
        panel();
        present(screen, 0, 0, screen.width, screen.height, 0, 0);
    }
    paint_cursor();
    dirty = -1;
    ime_dirty = 0;
    redraw = 0;
}

static int launch(int id) {
    struct window *win = &windows[id];
    if (win->pid != 0) {
        return 1;
    }
    const size_t area = (size_t)win->client.width * (size_t)win->client.height;
    uint32_t *buffer = scene_map(area * 2U * sizeof(*buffer));
    if (!buffer) {
        return 0;
    }
    const char *args[] = {win->path};
    const int64_t pid = spawn(1, args);
    if (pid <= 0) {
        scene_unmap(buffer);
        return 0;
    }
    win->client.pixels = buffer;
    win->staging = buffer + area;
    win->pid = (uint64_t)pid;
    win->accepts_text = win->open = win->ready = win->minimized = win->count = win->head = 0;
    struct surface stage = {win->staging, win->client.width, win->client.height};
    box(stage, 0, 0, stage.width, stage.height, 0xff102536);
    win->pending_top = 0;
    win->pending_end = stage.height;
    return 1;
}

static void activate(int id) {
    if (launch(id)) {
        cancel_composition();
        focus = id;
        windows[id].minimized = 0;
        redraw = 1;
    }
}

static struct window_packet *enqueue(int id, uint32_t operation, uint32_t key, int x, int y) {
    struct window *w = &windows[id];
    if (!w->ready || w->minimized || w->count >= QUEUE) {
        return 0;
    }
    struct window_packet *event = &w->events[(w->head + w->count) % QUEUE];
    *event = (struct window_packet){
        .operation = operation, .key = key, .x = (uint32_t)x, .y = (uint32_t)y
    };
    ++w->count;
    return event;
}

static void service(int id) {
    struct window *w = &windows[id];
    if (w->pid == 0) {
        return;
    }
    struct scene_exit_status status;
    if (scene_call(SCENE_SYS_TRY_WAIT, w->pid, (uintptr_t)&status, 0, 0) > 0) {
        if (scene_unmap(w->client.pixels) < 0) {
            _Exit(9);
        }
        w->staging = w->client.pixels = 0;
        w->pid = 0;
        w->ready = 0;
        if (drag == id) {
            drag = -1;
        }
        if (focus == id) {
            cancel_composition();
            focus = 1 - id;
        }
        redraw = 1;
        if (status.fault || status.code) {
            puts("Desktop client abnormal exit");
        } else {
            puts(id == COUNTER ? "Desktop reaped counter" : "Desktop reaped terminal");
        }
        return;
    }
    while (w->count != 0 && send_message(w->pid, &w->events[w->head],
        sizeof(struct window_packet), 0) > 0) {
        w->head = (w->head + 1) % QUEUE;
        --w->count;
    }
}

/* Stage drawing separately. Switching focus or dragging must never reveal
 * half of a client update, even if a mailbox filled before COMMIT. */
static void damage(struct window *w, int y, int height) {
    if (y < w->pending_top) {
        w->pending_top = y;
    }
    if (y + height > w->pending_end) {
        w->pending_end = clamp(y + height, 0, w->client.height);
    }
}

static void commit(struct window *w, int id) {
    const int top = w->pending_top;
    const int end = w->pending_end;
    if (end <= top) {
        return;
    }
    const int offset = top * w->client.width;
    memcpy(w->client.pixels + offset, w->staging + offset,
        (size_t)(end - top) * (size_t)w->client.width * sizeof(uint32_t));
    w->pending_top = w->client.height;
    w->pending_end = 0;
    if (!w->ready || (dirty != -1 && dirty != id)) {
        redraw = 1;
    }
    w->ready = 1;
    if (dirty != id || top < dirty_top) {
        dirty_top = top;
    }
    if (dirty != id || end > dirty_end) {
        dirty_end = end;
    }
    dirty = id;
}

static void receive(void) {
    struct scene_message message;
    for (int i = 0; i < 64; ++i) {
        const int64_t n = receive_message(&message, 0);
        if (n < 0) {
            break;
        }
        const int id = windows[0].pid == message.sender ? 0 : 1;
        struct window *w = &windows[id];
        if (message.sender != w->pid || n != sizeof(struct window_packet)) {
            continue;
        }
        struct window_packet p;
        memcpy(&p, message.bytes, sizeof(p));
        struct surface stage = {w->staging, w->client.width, w->client.height};
        if (p.operation == WINDOW_OPEN) {
            w->open = 1;
            w->accepts_text = (p.key & WINDOW_ACCEPT_TEXT) != 0;
        } else if (w->open && p.operation == WINDOW_COMMIT) {
            commit(w, id);
        } else if (w->open && p.x < (uint32_t)w->client.width && p.y < (uint32_t)w->client.height) {
            if (p.operation == WINDOW_FILL && p.width <= (uint32_t)w->client.width &&
                p.height <= (uint32_t)w->client.height) {
                box(stage, (int)p.x, (int)p.y, (int)p.width, (int)p.height, p.color);
                damage(w, (int)p.y, (int)p.height);
            } else if (p.operation == WINDOW_TEXT && p.width > 0 && p.width <= 8) {
                p.text[sizeof(p.text) - 1U] = 0;
                label(stage, (int)p.x, (int)p.y, p.text, (int)p.width, p.color);
                damage(w, (int)p.y, 8 * (int)p.width);
            }
        }
    }
}

static void change_layout(void) {
    cancel_composition();
    ime.enabled = false;
    composition.layout = composition.layout == SCENE_KEYBOARD_LAYOUT_DE
        ? SCENE_KEYBOARD_LAYOUT_US : composition.layout + 1;
    redraw = 1;
}

static void toggle_pinyin(void) {
    cancel_composition();
    ime.enabled = !ime.enabled;
    redraw = 1;
}

/* A commit is one mailbox record. On backpressure retain the edit for
 * another selection rather than queuing part of the chosen phrase. */
static void commit_pinyin(const struct pinyin *before, const char *out) {
    if (ime.length) {
        ime_dirty = 1;
    } else {
        redraw = 1;
    }
    if (out[0]) {
        struct window_packet *packet = enqueue(focus, WINDOW_INSERT, 0, 0, 0);
        if (!packet) {
            ime = *before;
            return;
        }
        _Static_assert(IME_OUTPUT <= sizeof(packet->text), "Pinyin commit too large");
        memcpy(packet->text, out, strlen(out) + 1U);
    }
}

static void route_pointer(const struct scene_event *event) {
    const int press = (event->changed & event->buttons & SCENE_BUTTON_LEFT) != 0;
    if (ime.length && press) {
        const struct pinyin before = ime;
        char out[IME_OUTPUT];
        if (pinyin_click(&ime, mx, my, screen.width, screen.height - BAR - 8, out)) {
            commit_pinyin(&before, out);
            return;
        }
        cancel_composition();
    }
    if (my >= screen.height - BAR) {
        if (!press) {
            return;
        }
        if (screen.width >= 760 && mx >= screen.width - 258 && mx < screen.width - 146) {
            toggle_pinyin();
            return;
        }
        if (mx >= screen.width - 136 && mx < screen.width - 20 &&
            my >= screen.height - BAR + 10 && my < screen.height - BAR + 48) {
            change_layout();
            return;
        }
        for (int id = 0; id < WINDOWS; ++id) {
            if (mx >= 164 + 158 * id && mx < 312 + 158 * id) {
                activate(id);
                return;
            }
        }
    }
    for (int i = 0; i < WINDOWS; ++i) {
        const int id = i == 0 ? focus : 1 - focus;
        struct window *w = &windows[id];
        const int x = mx - w->x;
        const int y = my - w->y;
        if (!w->ready || w->minimized || x < 0 || y < 0 || x >= w->client.width ||
            y >= w->client.height + TITLE) {
            continue;
        }
        if (y >= TITLE && (event->wheel || event->horizontal ||
            (event->changed & ~SCENE_BUTTON_LEFT))) {
            struct window_packet *packet = enqueue(id, WINDOW_POINTER, 0, x, y - TITLE);
            if (packet) {
                packet->pointer.wheel = event->wheel;
                packet->pointer.horizontal = event->horizontal;
                packet->pointer.buttons = event->buttons;
                packet->pointer.changed = event->changed;
            }
        }
        if (!press) {
            return;
        }
        if (id != focus) {
            activate(id);
        }
        if (y >= TITLE) {
            enqueue(id, WINDOW_CLICK, 0, x, y - TITLE);
        } else if (x >= w->client.width - 42) {
            enqueue(id, WINDOW_CLOSE, 0, 0, 0);
        } else if (x >= w->client.width - 82) {
            cancel_composition();
            w->minimized = 1;
            focus = 1 - id;
            redraw = 1;
        } else {
            drag = id;
            drag_x = x;
            drag_y = y;
        }
        return;
    }
}

static uint32_t edit_action(uint32_t code, uint32_t modifiers) {
    if (modifiers & SCENE_KEY_MODIFIER_CONTROL) {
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
        case SCENE_KEY_LEFT: return SCENE_SPECIAL_LEFT;
        case SCENE_KEY_RIGHT: return SCENE_SPECIAL_RIGHT;
        case SCENE_KEY_UP: return SCENE_SPECIAL_UP;
        case SCENE_KEY_DOWN: return SCENE_SPECIAL_DOWN;
        case SCENE_KEY_DELETE: return SCENE_SPECIAL_DELETE;
        case SCENE_KEY_HOME: return SCENE_SPECIAL_HOME;
        case SCENE_KEY_END: return SCENE_SPECIAL_END;
        default: return 0;
    }
}

static void keyboard(const struct scene_raw_event *raw) {
    const uint32_t code = raw->event.key;
    const uint32_t modifiers = raw->event.modifiers;
    const bool repeat = (raw->flags & SCENE_RAW_REPEAT) != 0;
    if (!(raw->flags & SCENE_RAW_PRESSED)) {
        return;
    }
    if (code == SCENE_KEY_F9 ||
        (code == SCENE_KEY_SPACE && (modifiers & SCENE_KEY_MODIFIER_CONTROL))) {
        if (!repeat) {
            toggle_pinyin();
        }
        return;
    }
    if (code == SCENE_KEY_F8 || code == SCENE_KEY_TAB) {
        if (!repeat && code == SCENE_KEY_F8) {
            change_layout();
        } else if (!repeat) {
            activate(1 - focus);
        }
        return;
    }
    const uint32_t action = edit_action(scene_key_action(code, modifiers), modifiers);
    if (ime.enabled && windows[focus].accepts_text && windows[focus].ready &&
        !windows[focus].minimized) {
        const uint32_t key = action ? action :
            scene_key_symbol(SCENE_KEYBOARD_LAYOUT_US, code, modifiers);
        const struct pinyin before = ime;
        char out[IME_OUTPUT];
        if (key && pinyin_key(&ime, key, out)) {
            commit_pinyin(&before, out);
            return;
        }
        if (before.length && !ime.length) {
            redraw = 1;
        }
        if (key) {
            enqueue(focus, WINDOW_KEY, key, 0, 0);
        }
        return;
    }
    if (action != 0) {
        const int cancel = composition.accent && (action == 27 || action == '\b');
        cancel_composition();
        if (!cancel) {
            enqueue(focus, WINDOW_KEY, action, 0, 0);
        }
        return;
    }
    const uint32_t previous = composition.accent;
    uint32_t scalars[2];
    const size_t count = scene_compose_key(&composition, code, modifiers, repeat, scalars);
    if (composition.accent != previous) {
        redraw = 1;
    }
    if (count <= (size_t)(QUEUE - windows[focus].count)) {
        for (size_t i = 0; i < count; ++i) {
            enqueue(focus, WINDOW_KEY, scalars[i], 0, 0);
        }
    }
}

static void input(const struct scene_raw_event *raw) {
    const struct scene_event *event = &raw->event;
    if (last_drop_count != raw->dropped) {
        cancel_composition();
        last_drop_count = raw->dropped;
    }
    if (event->type == SCENE_EVENT_KEYCODE) {
        keyboard(raw);
        return;
    }
    restore_cursor();
    mx = clamp(mx + event->dx, 0, screen.width - 1);
    my = clamp(my + event->dy, 0, screen.height - 1);
    if (drag >= 0 && (event->buttons & SCENE_BUTTON_LEFT) != 0) {
        struct window *w = &windows[drag];
        w->x = clamp(mx - drag_x, 2, screen.width - w->client.width - 2);
        w->y = clamp(my - drag_y, 2, screen.height - BAR - TITLE - w->client.height - 4);
        redraw = 1;
    }
    if ((event->buttons & SCENE_BUTTON_LEFT) == 0) {
        drag = -1;
    }
    if (drag < 0 && (event->changed || event->wheel || event->horizontal)) {
        route_pointer(event);
    }
    paint_cursor();
}

int main(void) {
    struct scene_display_mode mode;
    if (scene_call(SCENE_SYS_DISPLAY, (uintptr_t)&mode, 0, 0, 0) < 0 ||
        mode.width < 640 || mode.height < 480) {
        puts("Desktop unavailable");
        return 0;
    }
    const int width = clamp((int)mode.width, 640, MAX_WIDTH);
    const int height = clamp((int)mode.height, 480, MAX_HEIGHT);
    const size_t area = (size_t)width * (size_t)height;
    pixels = scene_map(area * 2U * sizeof(*pixels));
    if (!pixels) {
        return 9;
    }
    background = pixels + area;
    screen = (struct surface){pixels, width, height};
    if (!font_init()) {
        puts("Desktop font load failed");
        return 6;
    }
    puts("Desktop bitmap font ready");
    if (!pinyin_init()) {
        puts("Desktop pinyin data failed");
        return 7;
    }
    puts("Desktop pinyin index ready");
#if defined(SCENEOS_PROGRAM_SELF_TEST)
    if (!pinyin_test()) {
        puts("Desktop pinyin test failed");
        return 8;
    }
    puts("Desktop pinyin candidates and bounds: verified");
    struct scene_blit invalid = {.x = mode.width, .width = 1, .height = 1, .stride = 1};
    if (scene_call(SCENE_SYS_DISPLAY, UINTPTR_MAX, 0, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_PRESENT, UINTPTR_MAX, 0, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_PRESENT, (uintptr_t)&invalid, 0, 0, 0) != -SCENE_EINVAL) {
        return 3;
    }
    invalid.x = 0;
    if (scene_call(SCENE_SYS_PRESENT, (uintptr_t)&invalid, 0, 0, 0) != -SCENE_EFAULT) {
        return 4;
    }
    puts("Desktop checked invalid mode and blit buffers");
    struct scene_raw_event first;
    struct scene_raw_event release;
    struct scene_event legacy;
    if (scene_call(SCENE_SYS_INPUT_RAW, UINTPTR_MAX, 0, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_INPUT_RAW, (uintptr_t)&first, 0, 0, 0) != 1 ||
        first.event.type != SCENE_EVENT_KEYCODE || first.event.key != SCENE_KEY_A ||
        first.event.modifiers != SCENE_KEY_MODIFIER_SHIFT || first.flags != SCENE_RAW_PRESSED ||
        first.reserved || first.dropped || !first.sequence ||
        scene_call(SCENE_SYS_INPUT_RAW, (uintptr_t)&release, 0, 0, 0) != 1 ||
        release.flags || release.event.key != SCENE_KEY_A ||
        release.sequence != first.sequence + 1U ||
        scene_call(SCENE_SYS_INPUT, UINTPTR_MAX, 0, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_INPUT, (uintptr_t)&legacy, 0, 0, 0) != 1 ||
        legacy.type != SCENE_EVENT_KEY || legacy.key != 'b' ||
        scene_call(SCENE_SYS_INPUT_RAW, (uintptr_t)&first, 0, 0, 0) != 0) {
        return 5;
    }
    puts("Desktop raw and legacy input retry: verified");
#endif
    struct surface wall = {background, screen.width, screen.height};
    wallpaper(wall);
    windows[0].x = clamp(screen.width / 22, 2, screen.width - (int)TERMINAL_W - 2);
    windows[0].y = screen.height / 7;
    windows[0].y = clamp(windows[0].y, 2, screen.height - BAR - TITLE - (int)TERMINAL_H - 4);
    windows[1].x = screen.width - (int)COUNTER_W - screen.width / 22;
    windows[1].y = screen.height / 3;
    mx = screen.width / 2;
    my = screen.height / 2;
    if (!launch(TERMINAL) || !launch(COUNTER)) {
        return 1;
    }
    for (;;) {
        receive();
        service(TERMINAL);
        service(COUNTER);
        if (!ready && (windows[0].pid == 0 || windows[1].pid == 0)) {
            return 2;
        }
        if ((ready || (windows[0].ready && windows[1].ready)) && (redraw || ime_dirty || dirty != -1)) {
            compose();
            if (!ready) {
                ready = 1;
                puts("Desktop ready");
            }
        }
        if (!ready) {
            (void)scene_call(SCENE_SYS_YIELD, 0, 0, 0, 0);
            continue;
        }
        struct scene_raw_event event;
        for (int i = 0; i < 64; ++i) {
            const uint64_t deadline = i == 0 ? now_ns() + 8000000U : 0;
            const int64_t got = scene_call(SCENE_SYS_INPUT_RAW, (uintptr_t)&event, deadline, 0, 0);
            if (got <= 0) {
                break;
            }
            input(&event);
        }
    }
}
