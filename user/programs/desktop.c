#include <draw.h>
#include <font.h>
#include <pinyin.h>
#include <preferences.h>
#include <unicode.h>
#include <bidi.h>
#include <scene/utf8.h>
#include "../desktop/windows.h"

int redraw;
static int hover_edge;
static int dirty = -1;
static int dirty_top, dirty_end;
static int ready;
struct scene_composition composition = {.layout = SCENE_KEYBOARD_LAYOUT_US};
struct pinyin ime;
static int ime_dirty;

void cancel_composition(void) {
    codepoint_cancel();
    if (ime.length) {
        pinyin_cancel(&ime);
        redraw = 1;
    }
    if (composition.accent != 0) {
        composition.accent = 0;
        redraw = 1;
    }
}

static int cursor_inset(void) {
    return (resizing() || hover_edge) ? scaled(13, screen.scale) : 0;
}

int cursor_left(void) {
    return clamp(pointer_x - cursor_inset(), 0, screen.stride - 1);
}

int cursor_top(void) {
    return clamp(pointer_y - cursor_inset(), 0, screen.rows - 1);
}

static void draw_cursor(struct surface overlay) {
    if (resizing() || hover_edge) {
        overlay.ox = pointer_x - cursor_left() - cursor_inset();
        overlay.oy = pointer_y - cursor_top() - cursor_inset();
        resize_cursor(overlay, resizing() ? resizing() : hover_edge);
        return;
    }
    pointer(overlay, 0, 0);
    const int badge = drag_badge(pointer_x, pointer_y);
    if (badge) {
        round_box(overlay, 14, 14, 18, 18, 4, badge > 0 ? 0xff007d76 : 0xffae3c20);
        label(overlay, 18, 16, badge > 0 ? "+" : "-", 2, 0xffffffff);
    }
}

static int panel_y, showing_layers;

static void software_frame(void);

static void cursor_damage(int show) {
    uint32_t cursor[CURSOR_PIXELS];
    struct surface overlay = canvas_at(cursor, CURSOR_SIDE, CURSOR_SIDE, screen.scale);
    const int left = cursor_left(), top = cursor_top();
    const int w = clamp(screen.stride - left, 0, overlay.stride);
    const int h = clamp(screen.rows - top, 0, overlay.rows);
    if (showing_layers) {
        if (redraw) {
            return;
        }
        memset(cursor, 0, sizeof(cursor));
    } else if (!show) {
        present(screen, left, top, w, h, left, top);
        return;
    } else {
        for (int j = 0; j < h; ++j) {
            memcpy(cursor + j * overlay.stride, screen.pixels + (top + j) * screen.stride + left,
                (size_t)w * sizeof(uint32_t));
        }
    }
    if (show) {
        draw_cursor(overlay);
    }
    if (showing_layers) {
        if (!compose_layers(left, top, w, h, panel_y, show ? &overlay : 0)) {
            software_frame();
            if (show) {
                cursor_damage(1);
            }
        }
    } else {
        present(overlay, 0, 0, w, h, left, top);
    }
}

enum { CAPTION_MIN = 1, CAPTION_CLOSE = 2, CAPTION_MAX = 4, CAPTION_PRESSED = 8 };
static int hover_id = -1, hover_button;
static uint64_t captured_pid;
static int captured_button;

static int caption_button(int x, const struct window *w) {
    const int right = w->client.width - x;
    if (right <= 42) {
        return CAPTION_CLOSE;
    }
    if (right <= 82) {
        return w->min_width ? CAPTION_MAX : CAPTION_MIN;
    }
    return w->min_width && right <= 122 ? CAPTION_MIN : 0;
}

static void hover_caption(void) {
    int id = -1, button = 0;
    hover_edge = 0;
    if (!control_active() && !taskbar_preview() && !shortcuts_capture() && drag < 0 && !menu && !system_active() && !selection_active() &&
            !switcher_active() && !review_active() && !ime.length && !codepoint_active() &&
            !drag_badge(pointer_x, pointer_y)) {
        for (int i = window_count - 1; i >= 0; --i) {
            const int slot = stacking[i];
            const struct window *w = &windows[slot];
            int x, y;
            if (!w->ready || w->minimized || !frame_hit(w, &x, &y)) {
                continue;
            }
            if (!captured_pid) {
                hover_edge = resize_edge(w, x, y);
            }
            if (y < TITLE && !resize_edge(w, x, y)) {
                button = caption_button(x, w);
                if (button && (!captured_pid ||
                        (captured_pid == w->pid && button == captured_button))) {
                    id = slot;
                }
            }
            break;
        }
    }
    if (id != hover_id || (id >= 0 && button != hover_button)) {
        hover_id = id;
        hover_button = button;
        redraw = 1;
    }
}

int caption_state(int id) {
    return hover_id == id ? hover_button | (captured_pid ? CAPTION_PRESSED : 0) : 0;
}

static void cancel_capture(void) {
    if (captured_pid) {
        captured_pid = 0;
        redraw = 1;
    }
}

void draw_window(struct surface dst, int id, int x, int y) {
    const struct window *win = &windows[id];
    const int w = win->client.width;
    const int h = win->client.height + TITLE;
    dst.ox = pixel_x(dst, x);
    dst.oy = pixel_y(dst, y);
    x = y = 0;
    for (int i = 10; i > 0; i -= 2) {
        round_box(dst, x - i, y - i + 6, w + 2 * i, h + 2 * i, 9 + i, 0x18031c34);
    }
    round_box(dst, x - 2, y - 2, w + 4, h + 6, 9,
        focus == id ? style(0xff92e4d6, 0xff7ad4cf) : style(0xff8ba6ae, 0xff40526c));
    round_box(dst, x, y, w, h + 2, 8, focus == id ?
        style(0xfff1f7f4, 0xff253a52) : style(0xffd9e5e6, 0xff1a2b40));
    const struct application *app = &applications[win->app];
    draw_app_icon(dst, win->app, x + 12, y + 8, 22);
    const char *name = win->overflow ? (w >= 242 ? "Input lost   Esc" : "Lost  Esc") : app->name;
    const int extra = win->min_width ? 40 : 0;
    const int full = (size_t)(w - 130 - extra) >= strlen(name) * 12U;
    const int caption = full ? 16 : (int)strlen(name) * 10 <= w - 130 - extra ? 14 : 12;
    sized_label(dst, x + 44, y + (full ? 12 : 13), name, caption,
        win->overflow ? style(0xffaa3416, 0xffffb699) : style(0xff152e40, 0xffeaf3f3));
    const int state = caption_state(id);
    const int pressed = state & CAPTION_PRESSED;
    const uint32_t ink = style(0xff365161, 0xffc6d7e7);
    if (state & CAPTION_CLOSE) {
        round_box(dst, x + w - 42, y, 42, TITLE, 6, pressed ? 0xffad2034 : 0xffd02d42);
    } else if (state & (CAPTION_MIN | CAPTION_MAX)) {
        round_box(dst, x + w - 82 - ((state & CAPTION_MIN) ? extra : 0), y, 40, TITLE, 5,
            pressed ? style(0xffa7c7d2, 0xff5a768f) : style(0xffc6dfe6, 0xff405d78));
    }
    box(dst, x + w - 68 - extra, y + 22, 14, 2, ink);
    if (win->min_width) {
        const int left = x + w - 69;
        const int size = win->maximized ? 11 : 14;
        const int top = y + (win->maximized ? 15 : 12);
        if (win->maximized) {
            box(dst, left + 3, top - 3, size, 2, ink);
            box(dst, left + size + 1, top - 3, 2, size, ink);
            box(dst, left + 3, top - 2, 2, 3, ink);
            box(dst, left + size, top + size - 5, 2, 2, ink);
        }
        box(dst, left, top, size, 2, ink);
        box(dst, left, top + size - 2, size, 2, ink);
        box(dst, left, top, 2, size, ink);
        box(dst, left + size - 2, top, 2, size, ink);
    }
    const uint32_t cross = state & CAPTION_CLOSE ? 0xffffffff : ink;
    for (int i = 0; i < 12; ++i) {
        box(dst, x + w - 28 + i, y + 13 + i, 2, 2, cross);
        box(dst, x + w - 28 + i, y + 24 - i, 2, 2, cross);
    }
    copy_client(dst, x, y, win, 0, win->client.height);
}

static void panel(void) {
    const int y = screen.height - BAR;
    box(screen, 0, y, screen.width, BAR, style(0xf5091d2e, 0xff07121f));
    box(screen, 0, y, screen.width, 1, 0x80547b8e);
    paint_launcher(y);
    const char *layout = ime.enabled ? "PIN" :
        composition.layout == SCENE_KEYBOARD_LAYOUT_US ? "US" :
        composition.layout == SCENE_KEYBOARD_LAYOUT_INTL ? "INTL" :
        composition.layout == SCENE_KEYBOARD_LAYOUT_DE ? "DE" : "AR";
    const int lx = screen.width - 136;
    round_box(screen, lx, y + 10, 116, 38, 8, 0xff183448);
    if (clipboard_hint()) {
        label(screen, lx + 10, y + 22, clipboard_hint(), 2, 0xff7fe5c4);
    } else {
        sized_label(screen, lx + 8, y + 22, "F8", 14, 0xffabc9d5);
        label(screen, lx + 34, y + 22, layout, 2, 0xffeaf3f3);
    }
    if (composition.accent) {
        char preview[2] = {(char)(composition.accent == 0xb4 ? 0x27 : composition.accent), 0};
        label(screen, lx + 92, y + 22, preview, 2, 0xff7fe5c4);
    }
    if (show_ime_hint()) {
        label(screen, lx - 122, y + 22, "F9 Pinyin", 2, 0xffabc9d5);
    }
    pinyin_panel(&ime, screen, y - 8);
    codepoint_panel();
    switcher_panel();
    resize_outline();
    shortcuts_overlay();
    system_panel();
}

static void software_frame(void) {
    showing_layers = 0;
    paint_background();
    for (int i = 0; i < window_count; ++i) {
        const int id = stacking[i];
        const struct window *win = &windows[id];
        if (win->ready && !win->minimized) {
            draw_window(screen, id, win->x, win->y);
        }
    }
    panel();
    present(screen, 0, 0, screen.stride, screen.rows, 0, 0);
}

static void client_damage(const struct window *win, int *x, int *y, int *w, int *h) {
    *x = pixel_x(screen, win->x);
    *y = pixel_y(screen, win->y) + scaled(TITLE, screen.scale) + pixel_y(win->client, dirty_top);
    *w = win->client.stride;
    *h = pixel_y(win->client, dirty_end) - pixel_y(win->client, dirty_top);
}

static void ime_damage(int *x, int *y, int *w, int *h) {
    const int left = (screen.width - IME_PANEL_WIDTH) / 2;
    const int top = screen.height - BAR - 8 - IME_PANEL_HEIGHT;
    *x = pixel_x(screen, left);
    *y = pixel_y(screen, top);
    *w = pixel_x(screen, left + IME_PANEL_WIDTH) - *x;
    *h = pixel_y(screen, top + IME_PANEL_HEIGHT) - *y;
}

static int layered_frame(void) {
    int x = 0, y = 0, w = screen.stride, h = screen.rows;
    if (showing_layers && !redraw && dirty >= 0 && !ime_dirty && !switcher_active() &&
            !taskbar_preview() &&
            !windows[dirty].minimized) {
        client_damage(&windows[dirty], &x, &y, &w, &h);
    } else {
        /* In layered mode screen holds only the transparent desktop UI.
         * Never include stale rows from a dismissed menu or review. */
        panel_y = resizing() || shortcuts_overlay_visible() || taskbar_preview() ||
            system_active() || menu || ime.length || codepoint_active() || switcher_active()
            ? 0 : pixel_y(screen, screen.height - BAR);
        memset(screen.pixels + panel_y * screen.stride, 0,
            (size_t)(screen.rows - panel_y) * (size_t)screen.stride * sizeof(uint32_t));
        panel();
        if (showing_layers && !redraw && dirty == -1 && ime_dirty && ime.length) {
            ime_damage(&x, &y, &w, &h);
        }
    }
    uint32_t pixels[CURSOR_PIXELS] = {0};
    struct surface cursor = canvas_at(pixels, CURSOR_SIDE, CURSOR_SIDE, screen.scale);
    draw_cursor(cursor);
    return compose_layers(x, y, w, h, panel_y, &cursor);
}

static void compose(void) {
    if (review_active()) {
        switcher_cancel();
        system_cancel();
        showing_layers = 0;
        review_paint();
        present(screen, 0, 0, screen.stride, screen.rows, 0, 0);
        review_presented();
    } else if (switcher_active() && switcher_frame()) {
        showing_layers = 0;
    } else if (layered) {
        showing_layers = layered_frame();
        if (!showing_layers) {
            software_frame();
        }
    } else if (!redraw && dirty == -1 && ime_dirty && ime.length) {
        int x, y, w, h;
        ime_damage(&x, &y, &w, &h);
        pinyin_panel(&ime, screen, screen.height - BAR - 8);
        present(screen, x, y, w, h, x, y);
    } else if (!redraw && !resizing() && !shortcuts_overlay_visible() && !taskbar_preview() &&
        !system_active() && !menu && !switcher_active() && !ime.length && !codepoint_active() &&
        dirty == focus && dirty >= 0 && !windows[dirty].minimized) {
        struct window *w = &windows[dirty];
        copy_client(screen, w->x, w->y, w, dirty_top, dirty_end);
        int x, y, width, height;
        client_damage(w, &x, &y, &width, &height);
        present(screen, x, y, width, height, x, y);
    } else {
        software_frame();
    }
    if (!showing_layers && !switcher_spatial()) {
        cursor_damage(1);
    }
    dirty = -1;
    ime_dirty = 0;
    redraw = 0;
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
    const int row = pixel_y(w->client, top);
    const int offset = row * w->client.stride;
    memcpy(w->client.pixels + offset, w->staging + offset,
        (size_t)(pixel_y(w->client, end) - row) * (size_t)w->client.stride * sizeof(uint32_t));
    layer_commit(w, top, end);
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
        const int id = window_from_pid(message.sender);
        if (id < 0 || n != sizeof(struct window_packet)) {
            continue;
        }
        struct window *w = &windows[id];
        struct window_packet p;
        memcpy(&p, message.bytes, sizeof(p));
        struct surface stage = w->client;
        stage.pixels = w->staging;
        if (p.operation == WINDOW_OPEN || p.operation == WINDOW_REGISTER) {
            register_window(id, &p);
        } else if (p.operation >= WINDOW_SETTINGS_GET && p.operation <= WINDOW_SETTINGS_SAVE) {
            preferences_request(id, &p);
        } else if (p.operation == WINDOW_CLIPBOARD_DATA || p.operation == WINDOW_FILE_DATA ||
                p.operation == WINDOW_COPY_SKIP) {
            clipboard_receive(message.sender, &p);
        } else if (p.operation == WINDOW_DRAG_DATA) {
            drag_receive(message.sender, &p);
        } else if (w->awaiting) {
            resize_ack(w, &p);
        } else if (w->open && p.operation == WINDOW_COMMIT) {
            if (w->item_view) {
                const uint32_t width = (uint32_t)w->client.width, height = (uint32_t)w->client.height;
                w->items = (struct bounds){0};
                w->context = (struct window_context){0};
                if (p.x < width && p.y < height && p.width <= width - p.x && p.height <= height - p.y) {
                    w->items = (struct bounds){(int)p.x, (int)p.y, (int)p.width, (int)p.height};
                    const struct window_context *c = &p.context;
                    if (c->field_x < width && c->field_width <= width - c->field_x &&
                            c->field_y < height && c->field_height <= height - c->field_y &&
                            c->list_height >= p.height && c->list_height <= height - p.y &&
                            (!p.height || c->selected_y == UINT32_MAX ||
                                (c->selected_y >= p.y && c->selected_y - p.y < p.height))) {
                        w->context = *c;
                    }
                }
            }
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
            } else if (p.operation == WINDOW_TEXT_SIZE && font_valid(p.width)) {
                p.text[sizeof(p.text) - 1U] = 0;
                sized_label(stage, (int)p.x, (int)p.y, p.text, (int)p.width, p.color);
                damage(w, (int)p.y, (int)p.width);
            } else if (p.operation == WINDOW_GLYPH || p.operation == WINDOW_GLYPH_SIZE) {
                const int height = positioned_glyph(stage, &p);
                if (height) {
                    damage(w, (int)p.y, height);
                }
            }
        }
    }
}

void change_layout(void) {
    cancel_composition();
    ime.enabled = false;
    composition.layout = composition.layout == SCENE_KEYBOARD_LAYOUT_AR
        ? SCENE_KEYBOARD_LAYOUT_US : composition.layout + 1;
    preferences_input();
    redraw = 1;
}

void toggle_pinyin(void) {
    cancel_composition();
    ime.enabled = !ime.enabled;
    preferences_input();
    redraw = 1;
}

/* Deliver the complete phrase in one record. Overflow cancels composition. */
static void commit_pinyin(const char *out) {
    if (ime.length) {
        ime_dirty = 1;
    } else {
        redraw = 1;
    }
    if (out[0]) {
        struct window_packet *packet = enqueue(focus, WINDOW_INSERT, 0, 0, 0);
        if (!packet) {
            return;
        }
        _Static_assert(IME_OUTPUT <= sizeof(packet->text), "Pinyin commit too large");
        memcpy(packet->text, out, strlen(out) + 1U);
    }
}

/* Pointer events do not carry keyboard state. Drop the cached modifiers
 * after an input gap so a lost Ctrl release cannot latch wheel zoom. */
static uint32_t held_modifiers;
static uint32_t solo_super;

static int zoom_modifier(uint32_t modifiers) {
    return (modifiers & (SCENE_KEY_MODIFIER_CONTROL | SCENE_KEY_MODIFIER_ALT |
        SCENE_KEY_MODIFIER_ALTGR)) == SCENE_KEY_MODIFIER_CONTROL;
}

static int in_items(const struct window *w, int x, int y) {
    return w->item_view && x >= w->items.x && x - w->items.x < w->items.width &&
        y >= w->items.y && y - w->items.y < w->items.height;
}

static void route_pointer(const struct scene_event *event) {
    const int press = (event->changed & event->buttons & SCENE_BUTTON_LEFT) != 0;
    if (press && codepoint_click(mx, my)) {
        return;
    }
    if (ime.length && press) {
        char out[IME_OUTPUT];
        if (pinyin_click(&ime, mx, my, screen.width, screen.height - BAR - 8, out)) {
            commit_pinyin(out);
            return;
        }
        cancel_composition();
    }
    for (int i = window_count - 1; i >= 0; --i) {
        const int id = stacking[i];
        struct window *w = &windows[id];
        int x, y;
        if (!w->ready || w->minimized || !frame_hit(w, &x, &y)) {
            continue;
        }
        shortcuts_cancel();
        if (event->changed & event->buttons & SCENE_BUTTON_RIGHT) {
            selection_cancel();
        }
        if (y < TITLE && (event->changed & event->buttons & SCENE_BUTTON_RIGHT)) {
            system_open(id, mx, my);
            return;
        }
        if (y >= TITLE && w->item_view &&
                (event->changed & event->buttons & SCENE_BUTTON_RIGHT)) {
            item_menu_open(id, x, y - TITLE);
            return;
        }
        if (y >= TITLE && w->selectable &&
                (event->changed & event->buttons & SCENE_BUTTON_RIGHT)) {
            text_menu_open(id, mx, my);
            return;
        }
        if (y >= TITLE && w->zoomable && event->wheel && !event->changed &&
                zoom_modifier(held_modifiers)) {
            enqueue(id, WINDOW_ZOOM, event->wheel > 0 ? WINDOW_ZOOM_IN : WINDOW_ZOOM_OUT, 0, 0);
            return;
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
            if (w->controls && y >= TITLE && !resize_edge(w, x, y)) {
                control_hover(id, x, y - TITLE);
            } else {
                control_cancel();
            }
            return;
        }
        if (id != focus) {
            activate(id);
        }
        const int edge = resize_edge(w, x, y);
        if (edge || !in_items(w, x, y - TITLE)) {
            drag_forget_click();
        }
        if (edge) {
            begin_drag(id, edge);
        } else if (y >= TITLE) {
            cancel_drag();
            if (w->selectable) {
                selection_begin(id, x, y - TITLE);
            } else if (w->controls && !in_items(w, x, y - TITLE)) {
                control_begin(id, x, y - TITLE);
            } else {
                drag_click(id, x, y - TITLE);
            }
        } else if (x >= 8 && x < 38) {
            system_open(id, w->x, w->y + TITLE);
        } else if (caption_button(x, w)) {
            cancel_drag();
            captured_pid = w->pid;
            captured_button = caption_button(x, w);
            redraw = 1;
        } else {
            begin_drag(id, 0);
        }
        return;
    }
    if (press) {
        drag_forget_click();
    }
    control_cancel();
    shortcuts_pointer(event);
}

static uint32_t edit_action(uint32_t code, uint32_t modifiers) {
    if (modifiers & SCENE_KEY_MODIFIER_CONTROL) {
        if (code == SCENE_KEY_A) {
            return 1;
        }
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
        case SCENE_KEY_PAGE_UP: return SCENE_SPECIAL_PAGE_UP;
        case SCENE_KEY_PAGE_DOWN: return SCENE_SPECIAL_PAGE_DOWN;
        case SCENE_KEY_F2: return SCENE_SPECIAL_RENAME;
        case SCENE_KEY_F5: return SCENE_SPECIAL_REFRESH;
        default: return 0;
    }
}

static void keyboard(const struct scene_raw_event *raw) {
    const uint32_t code = raw->event.key;
    const uint32_t modifiers = raw->event.modifiers;
    const bool repeat = (raw->flags & SCENE_RAW_REPEAT) != 0;
    const bool pressed = (raw->flags & SCENE_RAW_PRESSED) != 0;
    if (pressed) {
        const int cancelling = code == SCENE_KEY_ESCAPE &&
            (captured_pid || shortcuts_capture() || drag >= 0 || selection_active() || control_active() || launcher_capture() ||
                drag_badge(pointer_x, pointer_y));
        launcher_cancel();
        shortcuts_cancel();
        control_cancel();
        selection_cancel();
        cancel_drag();
        cancel_capture();
        drag_cancel();
        if (cancelling) {
            return;
        }
    }
    const uint32_t other = SCENE_KEY_MODIFIER_CONTROL | SCENE_KEY_MODIFIER_ALT;
    if (code == SCENE_KEY_LEFT_SUPER || code == SCENE_KEY_RIGHT_SUPER) {
        if (pressed && !repeat) {
            solo_super = solo_super || (modifiers & (other | SCENE_KEY_MODIFIER_SHIFT)) ? 0 : code;
        } else if (!pressed) {
            if (solo_super == code && !(modifiers & SCENE_KEY_MODIFIER_SUPER)) {
                system_cancel();
                switcher_cancel();
                launcher_toggle();
            }
            solo_super = 0;
        }
        return;
    }
    if (pressed) {
        solo_super = 0;
        if (modifiers & SCENE_KEY_MODIFIER_SUPER) {
            /* Never leak unsupported chords into the focused text client. */
            if (!repeat && !(modifiers & other) && code != SCENE_KEY_LEFT_SHIFT &&
                    code != SCENE_KEY_RIGHT_SHIFT) {
                system_cancel();
                switcher_cancel();
                cancel_composition();
                if (code == SCENE_KEY_TAB) {
                    switcher_key(SCENE_KEY_F7, modifiers, 0, 1);
                } else {
                    launcher_super(code, (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0);
                }
            }
            return;
        }
    }
    if (switcher_key(code, modifiers, repeat, pressed) || !pressed) {
        if (switcher_active()) {
            system_cancel();
        }
        return;
    }
    if (taskbar_key(code, modifiers, repeat) || system_key(code, modifiers, repeat)) {
        return;
    }
    if (focus < 0 && !menu && shortcuts_key(code, modifiers, repeat)) {
        return;
    }
    if (!menu && !repeat && code == SCENE_KEY_F10 && history_open()) {
        return;
    }
    if (launcher_key(code, modifiers, repeat)) {
        return;
    }
    if (code == SCENE_KEY_F4 && (modifiers & SCENE_KEY_MODIFIER_ALT)) {
        if (!repeat && focus >= 0 && windows[focus].ready) {
            request_close(focus);
        }
        return;
    }
    if (code == SCENE_KEY_F9 ||
        (code == SCENE_KEY_SPACE && !codepoint_active() && (modifiers & SCENE_KEY_MODIFIER_CONTROL))) {
        if (!repeat) {
            toggle_pinyin();
        }
        return;
    }
    if (code == SCENE_KEY_F8) {
        if (!repeat) {
            change_layout();
        }
        return;
    }
    if (focus < 0 || windows[focus].closing) {
        return;
    }
    const uint32_t action = edit_action(scene_key_action(code, modifiers), modifiers);
    struct window *w = &windows[focus];
    if (!w->ready) {
        if (action || scene_key_symbol(composition.layout, code, modifiers)) {
            window_input_lost(focus);
        }
        return;
    }
    if (w->overflow) {
        if (!repeat && action == 27 && w->count < EVENT_LIMIT) {
            w->overflow = 0;
            redraw = 1;
        }
        return;
    }
    if (w->accepts_text && codepoint_key(code, modifiers, repeat)) {
        return;
    }
    if (code == SCENE_KEY_TAB) {
        if (!ime.length && !composition.accent) {
            enqueue(focus, WINDOW_KEY, '\t', (int)modifiers, 0);
        }
        return;
    }
    if (w->document && code == SCENE_KEY_S && zoom_modifier(modifiers) &&
            !(modifiers & SCENE_KEY_MODIFIER_SHIFT)) {
        if (!repeat && !ime.length && !composition.accent) {
            enqueue(focus, WINDOW_KEY, WINDOW_SAVE, (int)modifiers, 0);
        }
        return;
    }
    if (w->item_view && !ime.length && !composition.accent) {
        const uint32_t shortcut = modifiers & (SCENE_KEY_MODIFIER_CONTROL | SCENE_KEY_MODIFIER_SHIFT |
            SCENE_KEY_MODIFIER_ALT | SCENE_KEY_MODIFIER_ALTGR);
        const int folder = shortcut == (SCENE_KEY_MODIFIER_CONTROL | SCENE_KEY_MODIFIER_SHIFT) &&
            code == SCENE_KEY_N;
        const int location = (shortcut == SCENE_KEY_MODIFIER_CONTROL && code == SCENE_KEY_L) ||
            (shortcut == SCENE_KEY_MODIFIER_ALT && code == SCENE_KEY_D);
        if (location || folder || (shortcut == SCENE_KEY_MODIFIER_ALT && (action == SCENE_SPECIAL_LEFT ||
                action == SCENE_SPECIAL_RIGHT || action == SCENE_SPECIAL_UP || action == '\n'))) {
            if (!repeat) {
                const uint32_t command = location ? WINDOW_LOCATION : folder ? WINDOW_NEW_FOLDER : action;
                enqueue(focus, WINDOW_KEY, command, (int)modifiers, 0);
            }
            return;
        }
    }
    if (w->zoomable && zoom_modifier(modifiers)) {
        if (code == SCENE_KEY_EQUAL || code == SCENE_KEY_KP_ADD) {
            enqueue(focus, WINDOW_ZOOM, WINDOW_ZOOM_IN, 0, 0);
            return;
        }
        if (code == SCENE_KEY_MINUS || code == SCENE_KEY_KP_SUBTRACT) {
            enqueue(focus, WINDOW_ZOOM, WINDOW_ZOOM_OUT, 0, 0);
            return;
        }
        if (code == SCENE_KEY_0 || code == SCENE_KEY_KP_0) {
            enqueue(focus, WINDOW_ZOOM, WINDOW_ZOOM_RESET, 0, 0);
            return;
        }
    }
    if (clipboard_key(code, modifiers, repeat)) {
        return;
    }
    if (ime.enabled && w->accepts_text) {
        const uint32_t key = action ? action :
            scene_key_symbol(SCENE_KEYBOARD_LAYOUT_US, code, modifiers);
        const int had_edit = ime.length != 0;
        char out[IME_OUTPUT];
        if (key && pinyin_key(&ime, key, out)) {
            commit_pinyin(out);
            return;
        }
        if (had_edit && !ime.length) {
            redraw = 1;
        }
        if (key) {
            enqueue(focus, WINDOW_KEY, key, (int)modifiers, 0);
        }
        return;
    }
    if (action != 0) {
        const int cancel = composition.accent && (action == 27 || action == '\b');
        cancel_composition();
        if (!cancel) {
            enqueue(focus, WINDOW_KEY, action, (int)modifiers, 0);
        }
        return;
    }
    if (!w->accepts_text && composition.layout == SCENE_KEYBOARD_LAYOUT_AR) {
        const uint32_t symbol = scene_key_symbol(SCENE_KEYBOARD_LAYOUT_US, code, modifiers);
        if (symbol) {
            enqueue(focus, WINDOW_KEY, symbol, (int)modifiers, 0);
        }
        return;
    }
    const uint32_t previous = composition.accent;
    uint32_t scalars[2];
    const size_t count = scene_compose_key(&composition, code, modifiers, repeat, scalars);
    if (composition.accent != previous) {
        redraw = 1;
    }
    if (count == 2 && composition.layout == SCENE_KEYBOARD_LAYOUT_AR && w->accepts_text) {
        struct window_packet *packet = enqueue(focus, WINDOW_INSERT, 0, 0, 0);
        if (packet) {
            uint8_t *bytes = (uint8_t *)packet->text;
            size_t used = scene_text_input_encode_utf8(scalars[0], bytes, 4);
            used += scene_text_input_encode_utf8(scalars[1], bytes + used, 4);
            bytes[used] = 0;
        }
        return;
    }
    if (count + (size_t)w->count <= EVENT_LIMIT) {
        for (size_t i = 0; i < count; ++i) {
            enqueue(focus, WINDOW_KEY, scalars[i], (int)modifiers, 0);
        }
    } else {
        window_input_lost(focus);
    }
}

static void input(const struct scene_raw_event *raw) {
    const struct scene_event *event = &raw->event;
    if (raw->flags & SCENE_RAW_GAP) {
        held_modifiers = solo_super = 0;
        taskbar_cancel();
        control_cancel();
        launcher_cancel();
        shortcuts_cancel();
        cancel_capture();
        selection_cancel();
        system_cancel();
        switcher_cancel();
        if (review_active()) {
            review_input(raw);
        }
        cancel_composition();
        drag_cancel();
        cancel_drag();
        window_input_lost(focus);
        if (menu) {
            menu = 0;
            redraw = 1;
        }
        /* Do not interpret the first event after a gap as a shortcut or
         * as the Esc used to resume a client. */
        return;
    }
    if (event->type == SCENE_EVENT_KEYCODE) {
        held_modifiers = event->modifiers;
        if (review_active()) {
            review_input(raw);
        } else {
            keyboard(raw);
        }
        return;
    }
    if (event->changed || event->wheel || event->horizontal) {
        solo_super = 0;
    }
    if ((event->changed & ~SCENE_BUTTON_LEFT) || event->wheel || event->horizontal) {
        drag_forget_click();
    }
    if (!switcher_active()) {
        cursor_damage(0);
    }
    if (raw->flags & SCENE_RAW_ABSOLUTE) {
        output_absolute(event->dx, event->dy);
    } else {
        output_pointer(event->dx, event->dy, settings.speed);
    }
    if (review_active()) {
        review_input(raw);
        cursor_damage(1);
        return;
    }
    if (switcher_active()) {
        switcher_pointer(event);
        return;
    }
    if (system_active()) {
        system_pointer(event);
        cursor_damage(1);
        return;
    }
    if (captured_pid) {
        hover_caption();
        if (!(event->buttons & SCENE_BUTTON_LEFT)) {
            const int id = hover_id;
            cancel_capture();
            if (id >= 0 && (event->changed & SCENE_BUTTON_LEFT)) {
                if (captured_button == CAPTION_CLOSE) {
                    request_close(id);
                } else if (captured_button == CAPTION_MAX) {
                    toggle_maximize(id);
                } else {
                    minimize(id);
                }
            }
        }
        cursor_damage(1);
        return;
    }
    if (control_pointer(event) || selection_pointer(event)) {
        hover_caption();
        cursor_damage(1);
        return;
    }
    if (drag_pointer(pointer_x, pointer_y, event)) {
        cursor_damage(1);
        return;
    }
    if (drag >= 0) {
        move_drag((event->buttons & SCENE_BUTTON_LEFT) != 0);
    } else if (shortcuts_capture()) {
        shortcuts_pointer(event);
    } else if (launcher_pointer(event, held_modifiers)) {
        shortcuts_cancel();
        drag_forget_click();
        control_cancel();
    } else {
        if (event->changed & event->buttons) {
            control_cancel();
        }
        route_pointer(event);
    }
    hover_caption();
    cursor_damage(1);
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
static int glyph_test(void) {
    uint32_t pixels[2 + 24 * 16] = {0};
    struct surface canvas = canvas_at(pixels + 1, 24, 16, 100);
    label(canvas, -4, -3, "A", 2, 0x8099ccff);
    label(canvas, 13, 6, "\xe4\xbd\xa0", 2, 0x8099ccff);
    unsigned shades = 0;
    for (int i = 1; i <= 24 * 16; ++i) {
        const uint32_t a = pixels[i] >> 24;
        if (a > 128 || (a && (pixels[i] & 0xffffff) != 0x99ccff)) {
            return 0;
        }
        shades += a > 0 && a < 128;
    }
    if (pixels[0] || pixels[24 * 16 + 1] || shades < 10 ||
            outline_mask(0x110000, 12, 16) || outline_mask('A', 0, 16) ||
            !outline_mask('A', 97, 64) || !outline_mask(0x4f60, 144, 96) ||
            outline_mask('A', 145, 96) || outline_mask(0x4f60, 144, 97)) {
        return 0;
    }
    memset(pixels, 0, sizeof(pixels));
    struct window_packet p = {.operation = WINDOW_GLYPH, .width = 2, .height = 1,
        .key = 1, .color = 0xff336699};
    const uint32_t values[] = {0xfefc, 0x64e, 0x110000};
    memcpy(p.text, values, sizeof(values));
    if (!positioned_glyph(canvas, &p) || pixels[11 * 24] != p.color) {
        return 0;
    }
    p.key = 2;
    p.x = 23;
    p.y = 15;
    if (!positioned_glyph(canvas, &p) || pixels[0] || pixels[24 * 16 + 1]) {
        return 0;
    }
    p.key = 3;
    if (positioned_glyph(canvas, &p)) {
        return 0;
    }
    p.key = 24;
    if (positioned_glyph(canvas, &p)) {
        return 0;
    }
    p.key = 1;
    p.width = 1;
    if (positioned_glyph(canvas, &p)) {
        return 0;
    }
    p.width = 2;
    p.height = 4;
    if (positioned_glyph(canvas, &p)) {
        return 0;
    }
    p.operation = WINDOW_GLYPH_SIZE;
    p.height = 18U << 8 | 3U;
    if (positioned_glyph(canvas, &p) != 18 || pixels[24 * 16 + 1]) {
        return 0;
    }
    p.height = 18U << 8 | 4U;
    if (positioned_glyph(canvas, &p)) {
        return 0;
    }
    p.height = UINT32_MAX & ~255U;
    if (positioned_glyph(canvas, &p)) {
        return 0;
    }
    p.operation = WINDOW_GLYPH;
    p.height = 0;
    p.x = UINT32_MAX;
    return !positioned_glyph(canvas, &p);
}
#endif

int main(void) {
    struct scene_display_mode mode;
    if (scene_call(SCENE_SYS_DISPLAY, (uintptr_t)&mode, 0, 0, 0) < 0 ||
        mode.width < 640 || mode.height < 480) {
        puts("Desktop unavailable");
        return 0;
    }
    if (!output_init((int)mode.width, (int)mode.height)) {
        return 9;
    }
    if (!font_init()) {
        puts("Desktop font load failed");
        return 6;
    }
    puts("Desktop bitmap font ready");
    puts(outline_init() ? "Desktop outline font ready" : "Desktop using bitmap fallback");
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
    if (!codepoint_test()) {
        return 14;
    }
    puts("Desktop supplementary glyphs and Unicode entry: verified");
    if (!unicode_conformance()) {
        puts("Unicode conformance failed");
        return 15;
    }
    puts("Unicode 16: 1093 grapheme tests and 19965 NFC tests passed");
    if (!bidi_conformance()) {
        puts("Bidirectional conformance failed");
        return 16;
    }
    puts("Unicode 16: 770241 bidi class and 91707 bidi character cases passed");
    if (!glyph_test()) {
        return 17;
    }
    puts("Desktop positioned glyph clipping and invalid requests: verified");
    if (!windows_test()) {
        return 10;
    }
    puts("Desktop registration and event pressure: verified");
    if (!clipboard_test()) {
        return 11;
    }
    puts("Desktop clipboard transfers, authorization and pressure: verified");
    if (!drag_test()) {
        return 12;
    }
    puts("Desktop drag routing, timeout, stale peers and pressure: verified");
    if (!preferences_test() || !output_test()) {
        return 13;
    }
    puts("Desktop settings permissions, record integrity and scale edges: verified");
    struct scene_blit invalid = {.x = mode.width, .width = 1, .height = 1, .stride = 1};
    if (scene_call(SCENE_SYS_DISPLAY, UINTPTR_MAX, 0, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_PRESENT, UINTPTR_MAX, 0, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_PRESENT, (uintptr_t)&invalid, 0, 0, 0) != -SCENE_EINVAL) {
        return 3;
    }
    invalid.x = 0;
    const uintptr_t request = (uintptr_t)&invalid;
    if (scene_call(SCENE_SYS_PRESENT, request, 0, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_PRESENT_SCALED, UINTPTR_MAX, 1, 1, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_PRESENT_SCALED, request, 1, 1, 1) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_PRESENT_SCALED, request, 0, 1, 0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_PRESENT_SCALED, request, 1, UINT64_MAX, 0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_PRESENT_SCALED, request, mode.width + 1U, 1, 0) != -SCENE_EINVAL) {
        return 4;
    }
    invalid.x = 1;
    if (scene_call(SCENE_SYS_PRESENT_SCALED, request, 1, 1, 0) != -SCENE_EINVAL) {
        return 4;
    }
    puts("Desktop checked invalid mode and blit buffers");
    struct scene_blit batch[2] = {
        {.width = 2, .height = 2, .stride = 2}, {.width = 1, .height = 1, .stride = 1, .x = 2}
    };
    const uintptr_t layers = (uintptr_t)batch;
    if (scene_call(SCENE_SYS_COMPOSE, layers, 0, 3, 3) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_COMPOSE, UINTPTR_MAX, 1, 3, 3) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_COMPOSE, layers, SCENE_LAYER_MAX + 1, 3, 3) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_COMPOSE, layers, 2, 3, 3) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_COMPOSE, layers, 1, UINT64_MAX, 3) != -SCENE_EINVAL) {
        return 4;
    }
    batch[1].x = 0;
    batch[1].reserved = 1;
    if (scene_call(SCENE_SYS_COMPOSE, layers, 2, 3, 3) != -SCENE_EINVAL) {
        return 4;
    }
    batch[1].reserved = 0;
    batch[0].pixels = (uintptr_t)batch;
    const int64_t capacity = scene_call(SCENE_SYS_COMPOSE, 0, 0, 0, 0);
    if ((capacity != -SCENE_ENODEV && capacity != SCENE_LAYER_MAX) ||
        scene_call(SCENE_SYS_COMPOSE, layers, 2, 3, 3) !=
            (capacity == -SCENE_ENODEV ? -SCENE_ENODEV : -SCENE_EFAULT)) {
        return 4;
    }
    /* The normal desktop now submits native pixels. Keep the legacy
     * fractional presentation and multi-layer ABI covered on VirGL. */
    const uint32_t sample[] = {0xff917432, 0xff2f5831, 0xff335544, 0xffe3f2d1};
    batch[0].pixels = (uintptr_t)sample;
    batch[1].pixels = (uintptr_t)sample;
    for (uint32_t percent = 125; percent <= 150; percent += 25) {
        const uint32_t logical_w = mode.width * 100 / percent;
        const uint32_t logical_h = mode.height * 100 / percent;
        batch[0].x = logical_w - 2U;
        batch[0].y = logical_h - 2U;
        batch[1].x = logical_w - 1U;
        batch[1].y = logical_h - 1U;
        const int64_t result = capacity == -SCENE_ENODEV ? -SCENE_ENODEV : 0;
        if (scene_call(SCENE_SYS_PRESENT_SCALED, layers, logical_w, logical_h, 0) != result ||
            scene_call(SCENE_SYS_COMPOSE, layers, 2, logical_w, logical_h) != result) {
            return 4;
        }
    }
    batch[0].x = batch[0].y = batch[1].x = batch[1].y = 0;
    batch[0].pixels = (uintptr_t)batch;
    batch[1].pixels = 0;
    puts("Desktop checked composition bounds and layer faults");
    struct scene_plane planes[3] = {
        {.image = batch[0]},
        {.image = batch[0], .left = -512, .right = 512, .top = -256, .bottom = 256,
            .left_depth = 1024, .right_depth = 1536},
        {.image = batch[1]}
    };
    const uintptr_t projection = (uintptr_t)planes;
    const int64_t spatial = scene_call(SCENE_SYS_PROJECT, 0, 0, 0, 0);
    if ((spatial != -SCENE_ENODEV && spatial != SCENE_LAYER_MAX) ||
        scene_call(SCENE_SYS_PROJECT, UINTPTR_MAX, 3, 2, 2) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_PROJECT, projection, 2, 2, 2) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_PROJECT, projection, SCENE_LAYER_MAX + 1, 2, 2) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_PROJECT, projection, 3, 3, 2) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_PROJECT, projection, 3, 2, 2) !=
            (spatial == -SCENE_ENODEV ? -SCENE_ENODEV : -SCENE_EFAULT)) {
        return 4;
    }
    /* The last logical texel starts at the centre of this canvas.
     * The two real framebuffer corners must still see the backdrop. */
    const uint32_t probe_pixels[] = {
        0xff38728f, 0xff38728f, 0xff38728f, 0xff38728f, 0xffb23628, 0
    };
    planes[0].image.pixels = (uintptr_t)probe_pixels;
    planes[1].image = (struct scene_blit){.pixels = (uintptr_t)(probe_pixels + 4),
        .width = 1, .height = 1, .stride = 1};
    planes[2].image.pixels = (uintptr_t)(probe_pixels + 5);
    if (scene_call(SCENE_SYS_PROJECT, projection, 3, 2, 2) !=
            (spatial == -SCENE_ENODEV ? -SCENE_ENODEV : 0)) {
        return 4;
    }
    planes[2].right_depth = 1;
    if (scene_call(SCENE_SYS_PROJECT, projection, 3, 2, 2) != -SCENE_EINVAL) {
        return 4;
    }
    planes[2].right_depth = 0;
    planes[1].left_depth = 0;
    if (scene_call(SCENE_SYS_PROJECT, projection, 3, 2, 2) != -SCENE_EINVAL) {
        return 4;
    }
    planes[1].left_depth = 1024;
    planes[1].top = INT32_MIN;
    if (scene_call(SCENE_SYS_PROJECT, projection, 3, 2, 2) != -SCENE_EINVAL) {
        return 4;
    }
    planes[1].top = -256;
    planes[1].left = 500; /* 500 / 1024 > 512 / 1536 */
    if (scene_call(SCENE_SYS_PROJECT, projection, 3, 2, 2) != -SCENE_EINVAL) {
        return 4;
    }
    puts("Desktop checked projection bounds and overlay faults");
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
        scene_call(SCENE_SYS_INPUT_RAW, (uintptr_t)&first, 0, 2, 0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_INPUT_RAW, (uintptr_t)&first, 0, SCENE_INPUT_ACCEPT_ABSOLUTE, 0) != 1 ||
        first.flags != SCENE_RAW_ABSOLUTE || first.event.type != SCENE_EVENT_POINTER ||
        first.event.dx != (int32_t)mode.width - 1 || first.event.dy ||
        scene_call(SCENE_SYS_INPUT, UINTPTR_MAX, 0, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_INPUT, (uintptr_t)&legacy, 0, 0, 0) != 1 ||
        legacy.type != SCENE_EVENT_POINTER || legacy.dx != 1 - (int32_t)mode.width || legacy.dy ||
        scene_call(SCENE_SYS_INPUT_RAW, (uintptr_t)&first, 0, 0, 0) != 1 ||
        first.flags || first.event.type != SCENE_EVENT_POINTER || first.event.dx ||
        first.event.dy != (int32_t)mode.height - 1 ||
        scene_call(SCENE_SYS_INPUT_RAW, (uintptr_t)&first, 0, 0, 0) != 0) {
        return 5;
    }
    puts("Desktop raw and legacy input retry: verified");
#endif
    layered = scene_call(SCENE_SYS_COMPOSE, 0, 0, 0, 0) >= WINDOWS + 3;
    preferences_init();
    shortcuts_init();
    const int terminal = launch(0);
    const int counter = launch(1);
    if (terminal < 0 || counter < 0) {
        return 1;
    }
    activate(terminal);
    for (;;) {
        receive();
        for (int i = 0; i < WINDOWS; ++i) {
            service(i);
        }
        clipboard_service();
        drag_service();
        if (ready) {
            shortcuts_tick();
            review_service();
            taskbar_tick();
            if (review_active()) {
                launcher_cancel();
                shortcuts_cancel();
                solo_super = 0;
            }
            if (captured_pid && (review_active() || window_from_pid(captured_pid) != focus)) {
                cancel_capture();
            }
            if (redraw) {
                hover_caption();
            }
        }
        if (!ready && (!windows[terminal].pid || !windows[counter].pid)) {
            return 2;
        }
        if ((ready || (windows[terminal].ready && windows[counter].ready)) &&
            (redraw || ime_dirty || dirty != -1)) {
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
        if (clipboard_waiting() || drag_waiting()) {
            sleep_until(now_ns() + 1000000U);
            continue;
        }
        struct scene_raw_event event;
        for (int i = 0; i < 64 && !clipboard_waiting() && !drag_waiting(); ++i) {
            const uint64_t deadline = i == 0 ? now_ns() + 8000000U : 0;
            const int64_t got = scene_call(SCENE_SYS_INPUT_RAW, (uintptr_t)&event, deadline,
                SCENE_INPUT_ACCEPT_ABSOLUTE, 0);
            if (got <= 0) {
                if (!got) {
                    review_idle();
                }
                break;
            }
            const int reviewing = review_active();
            const int switching = switcher_active();
            input(&event);
            /* Present each new pick map before interpreting a click. */
            if ((reviewing && !review_active()) || switching != switcher_active() ||
                (switching && (event.event.type == SCENE_EVENT_KEYCODE || event.event.wheel))) {
                break;
            }
        }
    }
}
