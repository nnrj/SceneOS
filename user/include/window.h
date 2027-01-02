#ifndef SCENE_WINDOW_H
#define SCENE_WINDOW_H

#include <scene.h>
#include <string.h>

/* One local window per process. Commands are clipped to its client area.
 * The desktop binds the sender PID to the window it launched. */
enum window_operation {
    WINDOW_OPEN = 1, WINDOW_FILL, WINDOW_TEXT, WINDOW_COMMIT,
    WINDOW_KEY, WINDOW_CLICK, WINDOW_CLOSE, WINDOW_POINTER, WINDOW_INSERT,
    WINDOW_REGISTER, WINDOW_REGISTERED, WINDOW_INPUT_LOST,
    WINDOW_COPY, WINDOW_CLIPBOARD_DATA, WINDOW_PASTE,
    WINDOW_DRAG_REQUEST, WINDOW_DRAG_DATA, WINDOW_DROP, WINDOW_DROP_DATA,
    WINDOW_FILE_DATA, WINDOW_THEME, WINDOW_SETTINGS_GET, WINDOW_SETTINGS_SET,
    WINDOW_SETTINGS_SAVE, WINDOW_SETTINGS_STATE, WINDOW_GLYPH,
    WINDOW_RESIZE, WINDOW_RESIZE_ACK, WINDOW_SELECT, WINDOW_COPY_SKIP,
    WINDOW_TEXT_SIZE, WINDOW_GLYPH_SIZE, WINDOW_ZOOM, WINDOW_CONTROL, WINDOW_CONTEXT,
    WINDOW_CLOSE_REQUEST
};

/* Fixed desktop commands only. A COMMIT can describe an edit field and
 * the rest of a list below its live rows. No application-supplied menu text. */
struct window_context {
    uint32_t flags, list_height, selected_y; /* UINT32_MAX when selection is offscreen */
    uint32_t field_x, field_y, field_width, field_height;
};

#define WINDOW_CONTEXT_LIST 1U
#define WINDOW_CONTEXT_EDITING 2U
#define WINDOW_CONTEXT_WRITABLE 4U
#define WINDOW_CONTEXT_ROW 1U
#define WINDOW_CONTEXT_FOLDER 2U
#define WINDOW_CONTEXT_FIELD 3U
#define WINDOW_CONTEXT_OPEN 4U
#define WINDOW_CONTEXT_RENAME 5U
#define WINDOW_CONTEXT_REMOVE 6U
#define WINDOW_CONTEXT_DETAILS 7U
#define WINDOW_CONTEXT_NEW 8U
#define WINDOW_CONTEXT_REFRESH 9U

struct window_packet {
    uint32_t operation;
    uint32_t x, y, width, height;
    uint32_t color;
    uint32_t key;
    union {
        char text[96];
        struct window_context context;
        struct {
            int32_t wheel, horizontal;
            uint32_t buttons, changed;
        } pointer;
    };
};

_Static_assert(sizeof(struct window_packet) <= SCENE_MESSAGE_MAX, "Window packet too large");
_Static_assert(sizeof(struct window_packet) == 124U, "Window wire size changed");

#define TERMINAL_W 616U
#define TERMINAL_H 374U
#define COUNTER_W 264U
#define COUNTER_H 200U
#define WINDOW_ACCEPT_TEXT 1U
#define WINDOW_CLIPBOARD 2U
#define WINDOW_DRAG_SOURCE 4U
#define WINDOW_DROP_TARGET 8U
#define WINDOW_PASTE_FILE 16U
#define WINDOW_THEMED 32U
#define WINDOW_RESIZABLE 64U
#define WINDOW_SELECTABLE 128U
#define WINDOW_ZOOMABLE 256U
#define WINDOW_CONTROLS 512U
#define WINDOW_ITEM_VIEW 1024U
/* The client receives ordered close requests and Ctrl+S. It may prompt,
 * cancel by remaining open, or exit normally when ready. */
#define WINDOW_DOCUMENT 2048U
#define WINDOW_SAVE 19U
#define WINDOW_LOCATION 12U
#define WINDOW_NEW_FOLDER 14U
#define WINDOW_DOUBLE_CLICK 2U
#define WINDOW_CONTROL_MOVE 1U
#define WINDOW_CONTROL_DOWN 2U
#define WINDOW_CONTROL_UP 3U
#define WINDOW_CONTROL_CANCEL 4U
#define WINDOW_ZOOM_RESET 0U
#define WINDOW_ZOOM_IN 1U
#define WINDOW_ZOOM_OUT 2U
#define WINDOW_SELECT_START 1U
#define WINDOW_SELECT_UPDATE 2U
#define WINDOW_SELECT_END 3U
#define WINDOW_SELECT_CANCEL 4U
#define WINDOW_PROTOCOL 1U

extern uint32_t window_theme;

static inline uint32_t style(uint32_t day, uint32_t night) {
    return window_theme ? night : day;
}

static inline uint64_t now_ns(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
}

static inline void window_send(struct window_packet *packet) {
    const int64_t parent = getppid();
    if (parent <= 0 || send_message((uint64_t)parent, packet, sizeof(*packet),
            now_ns() + UINT64_C(5000000000))
        != sizeof(*packet)) {
        _Exit(1);
    }
}

static inline void window_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
    struct window_packet packet = {.operation = WINDOW_FILL, .x = x, .y = y,
        .width = w, .height = h, .color = color};
    window_send(&packet);
}

static inline void window_send_text(uint32_t operation, uint32_t x, uint32_t y, const char *text,
    uint32_t size, uint32_t color) {
    struct window_packet packet = {.operation = operation, .x = x, .y = y,
        .width = size, .color = color};
    size_t n = strlen(text);
    if (n >= sizeof(packet.text)) {
        n = sizeof(packet.text) - 1;
        /* Leave a truncated UTF-8 scalar entirely for the next packet. */
        while (n > 0 && ((unsigned char)text[n] & 0xc0U) == 0x80U) {
            --n;
        }
    }
    memcpy(packet.text, text, n);
    window_send(&packet);
}

static inline void window_text(uint32_t x, uint32_t y, const char *text, uint32_t scale,
    uint32_t color) {
    window_send_text(WINDOW_TEXT, x, y, text, scale, color);
}

static inline void window_text_size(uint32_t x, uint32_t y, const char *text, uint32_t height,
    uint32_t color) {
    window_send_text(WINDOW_TEXT_SIZE, x, y, text, height, color);
}

static inline void window_control(uint32_t operation) {
    struct window_packet packet = {.operation = operation};
    window_send(&packet);
}

/* Publish the draggable list together with its frame. Everything else
 * belongs to buttons, including dialogs that cover the entire list. */
static inline void window_commit_items(uint32_t x, uint32_t y, uint32_t width, uint32_t height,
        struct window_context context) {
    struct window_packet packet = {.operation = WINDOW_COMMIT, .x = x, .y = y,
        .width = width, .height = height, .context = context};
    window_send(&packet);
}

static inline int window_event(struct window_packet *packet, uint64_t deadline) {
    struct scene_message message;
    const int64_t n = receive_message(&message, deadline);
    const int64_t parent = getppid();
    if (parent <= 0) {
        return -1;
    }
    if (n == -SCENE_EAGAIN || n == -SCENE_ETIMEDOUT) {
        return 0;
    }
    if (n < 0) {
        return -1;
    }
    if (n != sizeof(*packet) || message.sender != (uint64_t)parent) {
        return 0;
    }
    memcpy(packet, message.bytes, sizeof(*packet));
    if (packet->operation == WINDOW_THEME) {
        window_theme = packet->key;
    }
    return 1;
}

/* A fresh client has no outstanding drawing or application messages.
 * Wait for allocation before spawning helpers or sending a first frame. */
static inline int window_register_min(uint32_t width, uint32_t height, uint32_t flags,
        uint32_t min_width, uint32_t min_height) {
    const int64_t desktop = scene_call(SCENE_SYS_WINDOW_PARENT, 0, 0, 0, 0);
    if (desktop <= 0) {
        return -SCENE_EACCES;
    }
    struct window_packet packet = {.operation = WINDOW_REGISTER, .x = WINDOW_PROTOCOL,
        .width = width, .height = height, .key = flags, .y = min_width, .color = min_height};
    const uint64_t deadline = now_ns() + UINT64_C(5000000000);
    if (send_message((uint64_t)desktop, &packet, sizeof(packet), deadline) != sizeof(packet) ||
        window_event(&packet, deadline) != 1 || packet.operation != WINDOW_REGISTERED ||
        packet.x != WINDOW_PROTOCOL || packet.key > 4095U ||
        (!packet.key && (packet.width != width || packet.height != height))) {
        return -SCENE_EIO;
    }
    if (!packet.key && (flags & WINDOW_THEMED)) {
        window_theme = packet.color;
    }
    return -(int)packet.key;
}

static inline int window_register(uint32_t width, uint32_t height, uint32_t flags) {
    return window_register_min(width, height, flags, 0, 0);
}

/* Acknowledge in drawing order. The desktop ignores earlier-size frames. */
static inline void window_resize_ack(const struct window_packet *request) {
    struct window_packet reply = {.operation = WINDOW_RESIZE_ACK, .key = request->key,
        .width = request->width, .height = request->height};
    window_send(&reply);
}

#endif
