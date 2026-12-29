#ifndef SCENE_INPUT_H
#define SCENE_INPUT_H

#include <scene/wait.h>
#include <scene/keys.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Boot reserve and allocation granularity. Bound memory held by noisy devices. */
#define SCENE_INPUT_QUEUE_CAPACITY 64U
#define SCENE_INPUT_MAX_CAPACITY 4096U
#define SCENE_INPUT_SUBSCRIBERS 8U

typedef uint64_t scene_input_subscription;
enum scene_input_mask {
    SCENE_INPUT_KEYS = 1U,
    SCENE_INPUT_POINTERS = 2U,
    SCENE_INPUT_ALL = SCENE_INPUT_KEYS | SCENE_INPUT_POINTERS
};

struct scene_input_backlog {
    size_t capacity;
    size_t pending;
    uint64_t dropped;
};

enum scene_input_event_type {
    SCENE_INPUT_EVENT_KEY = 1,
    SCENE_INPUT_EVENT_POINTER
};

enum scene_pointer_buttons {
    SCENE_POINTER_BUTTON_LEFT = 1U << 0,
    SCENE_POINTER_BUTTON_RIGHT = 1U << 1,
    SCENE_POINTER_BUTTON_MIDDLE = 1U << 2,
    SCENE_POINTER_BUTTON_SIDE = 1U << 3,
    SCENE_POINTER_BUTTON_EXTRA = 1U << 4
};

struct scene_key_event {
    enum scene_key_code code;
    uint8_t modifiers;
    bool pressed;
    bool repeat;
};

struct scene_pointer_event {
    int32_t delta_x;
    int32_t delta_y;
    int32_t wheel_delta; /* Relative detents: positive up, negative down. */
    uint8_t buttons;
    uint8_t changed_buttons;
    int32_t horizontal_delta; /* Relative detents: positive right. */
    bool absolute; /* X and Y span 0..65535 inclusive, origin at top left. */
};

struct scene_input_event {
    uint64_t sequence;
    enum scene_input_event_type type;
    bool gap; /* Primary FIFO only, set on the first event following a loss. */
    union {
        struct scene_key_event key;
        struct scene_pointer_event pointer;
    };
};

void scene_input_init(void);
/* BSP ordinary context only. Growth preserves queued events and waiters.
 * Trim succeeds only with an empty queue. Bootstrap services pressure. */
bool scene_input_reserve(size_t minimum);
bool scene_input_trim(void);
void scene_input_maintain(void);
size_t scene_input_capacity(void);
bool scene_input_push_key(const struct scene_key_event *event);
bool scene_input_push_pointer(const struct scene_pointer_event *event);
bool scene_input_pop(struct scene_input_event *event);
/* Blocking alternative for the primary consumer, in an initialized worker thread. */
bool scene_input_wait(struct scene_input_event *event);
/* Output changes only on SCENE_WAIT_SATISFIED. */
enum scene_wait_result scene_input_wait_until(
    struct scene_input_event *event, uint64_t deadline_ns
);
size_t scene_input_pending(void);
uint64_t scene_input_dropped(void);

/* Independent filtered FIFOs for kernel consumers. Open and close in BSP
 * ordinary context with IF set. Zero is never a valid subscription. Closing
 * discards unread copies and cancels outstanding waits without touching the
 * primary stream. A successful push still means the primary FIFO accepted it. */
scene_input_subscription scene_input_subscribe(uint32_t mask, size_t capacity);
bool scene_input_unsubscribe(scene_input_subscription id);
bool scene_input_backlog(scene_input_subscription id, struct scene_input_backlog *out);
bool scene_input_read(scene_input_subscription id, struct scene_input_event *event);
enum scene_wait_result scene_input_read_until(
    scene_input_subscription id, struct scene_input_event *event, uint64_t deadline_ns
);

#endif
