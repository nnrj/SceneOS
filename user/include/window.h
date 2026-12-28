#ifndef SCENE_WINDOW_H
#define SCENE_WINDOW_H

#include <scene.h>
#include <string.h>

/* One local window per process. Commands are clipped to its client area.
 * The desktop binds the sender PID to the window it launched. */
enum window_operation {
    WINDOW_OPEN = 1, WINDOW_FILL, WINDOW_TEXT, WINDOW_COMMIT,
    WINDOW_KEY, WINDOW_CLICK, WINDOW_CLOSE, WINDOW_POINTER, WINDOW_INSERT
};

struct window_packet {
    uint32_t operation;
    uint32_t x, y, width, height;
    uint32_t color;
    uint32_t key;
    union {
        char text[96];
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

static inline uint64_t now_ns(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
}

static inline void window_send(struct window_packet *packet) {
    const int64_t parent = getppid();
    if (parent <= 0 || send_message((uint64_t)parent, packet, sizeof(*packet), UINT64_MAX)
        != sizeof(*packet)) {
        _Exit(1);
    }
}

static inline void window_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color) {
    struct window_packet packet = {.operation = WINDOW_FILL, .x = x, .y = y,
        .width = w, .height = h, .color = color};
    window_send(&packet);
}

static inline void window_text(uint32_t x, uint32_t y, const char *text, uint32_t scale,
    uint32_t color) {
    struct window_packet packet = {.operation = WINDOW_TEXT, .x = x, .y = y,
        .width = scale, .color = color};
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

static inline void window_control(uint32_t operation) {
    struct window_packet packet = {.operation = operation};
    window_send(&packet);
}

static inline void window_open_text(void) {
    struct window_packet packet = {.operation = WINDOW_OPEN, .key = WINDOW_ACCEPT_TEXT};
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
    return 1;
}

#endif
