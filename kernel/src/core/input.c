#include <scene/arch.h>
#include <scene/heap.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/thread.h>
#include <scene/timer.h>

#define BLOCK_SIZE SCENE_INPUT_QUEUE_CAPACITY
#define QUIET_TICKS 100U
_Static_assert(SCENE_INPUT_MAX_CAPACITY % BLOCK_SIZE == 0, "Input block alignment");

struct event_slot {
    struct scene_input_event event;
    struct event_slot *next;
};

struct event_block {
    struct event_block *next;
    struct event_slot slots[BLOCK_SIZE];
};

/* BSP only. The IRQ path manipulates individual slots in constant time.
 * Splicing a prepared chain never moves buffered events or waiter links. */
static struct event_block initial;
static struct event_block *extras;
static struct event_slot *available;
static struct event_slot *head;
static struct event_slot *tail;
static size_t capacity;
static size_t pending;
static uint64_t next_sequence;
static uint64_t dropped_events;
static bool primary_gap;
static struct scene_wait_queue input_waiters;
static bool resizing;
static bool pressure;
static uint64_t last_activity;

/* Wait queue addresses remain stable even after a close. A notified thread
 * rechecks the handle with IF clear before looking at a recycled slot. */
struct subscriber {
    scene_input_subscription id;
    struct scene_wait_queue waiters;
    struct scene_input_event *events;
    struct scene_input_backlog backlog;
    size_t first;
    uint32_t mask;
};

static struct subscriber subscribers[SCENE_INPUT_SUBSCRIBERS];
static scene_input_subscription next_id = 1;

static struct subscriber *find_subscriber(scene_input_subscription id) {
    if (id != 0) {
        for (size_t i = 0; i < SCENE_INPUT_SUBSCRIBERS; ++i) {
            if (subscribers[i].id == id) {
                return &subscribers[i];
            }
        }
    }
    return 0;
}

scene_input_subscription scene_input_subscribe(uint32_t mask, size_t size) {
    if (!scene_arch_interrupts_enabled() || !capacity || !size ||
        size > SCENE_INPUT_MAX_CAPACITY || !mask || (mask & ~(uint32_t)SCENE_INPUT_ALL)) {
        return 0;
    }
    struct scene_input_event *events = scene_heap_allocate(
        size * sizeof(*events), _Alignof(struct scene_input_event)
    );
    if (!events) {
        return 0;
    }
    const uint64_t state = scene_arch_interrupts_save();
    for (size_t i = 0; next_id && i < SCENE_INPUT_SUBSCRIBERS; ++i) {
        if (!subscribers[i].id) {
            const scene_input_subscription id = next_id++;
            subscribers[i] = (struct subscriber){
                .id = id, .mask = mask, .events = events, .backlog.capacity = size
            };
            scene_arch_interrupts_restore(state);
            return id;
        }
    }
    scene_arch_interrupts_restore(state);
    if (!scene_heap_free(events)) {
        scene_panic("Input subscription rollback failed");
    }
    return 0;
}

bool scene_input_unsubscribe(scene_input_subscription id) {
    if (!scene_arch_interrupts_enabled()) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    struct subscriber *s = find_subscriber(id);
    if (!s) {
        scene_arch_interrupts_restore(state);
        return false;
    }
    struct scene_input_event *events = s->events;
    (void)scene_wait_queue_wake_all(&s->waiters);
    *s = (struct subscriber){0};
    scene_arch_interrupts_restore(state);
    if (!scene_heap_free(events)) {
        scene_panic("Input subscription storage lost");
    }
    return true;
}

bool scene_input_backlog(scene_input_subscription id, struct scene_input_backlog *out) {
    const uint64_t state = scene_arch_interrupts_save();
    const struct subscriber *s = find_subscriber(id);
    if (s && out) {
        *out = s->backlog;
    }
    scene_arch_interrupts_restore(state);
    return s && out;
}

static bool take(struct subscriber *s, struct scene_input_event *event) {
    if (!s->backlog.pending) {
        return false;
    }
    *event = s->events[s->first];
    s->first = (s->first + 1U) % s->backlog.capacity;
    --s->backlog.pending;
    return true;
}

bool scene_input_read(scene_input_subscription id, struct scene_input_event *event) {
    const uint64_t state = scene_arch_interrupts_save();
    struct subscriber *s = find_subscriber(id);
    const bool ok = s && event && take(s, event);
    scene_arch_interrupts_restore(state);
    return ok;
}

struct read_context {
    struct subscriber *subscriber;
    scene_input_subscription id;
    struct scene_input_event *event;
    bool closed;
};

static bool readable(void *context) {
    struct read_context *request = context;
    request->closed = request->subscriber->id != request->id;
    return request->closed || take(request->subscriber, request->event);
}

enum scene_wait_result scene_input_read_until(
    scene_input_subscription id, struct scene_input_event *event, uint64_t deadline_ns
) {
    const uint64_t state = scene_arch_interrupts_save();
    struct subscriber *s = find_subscriber(id);
    scene_arch_interrupts_restore(state);
    if (!s || !event) {
        return SCENE_WAIT_INVALID;
    }
    struct read_context request = {.subscriber = s, .id = id, .event = event};
    const enum scene_wait_result result = scene_thread_wait_until(
        &s->waiters, readable, &request, deadline_ns
    );
    return request.closed ? SCENE_WAIT_CANCELLED : result;
}

/* A full ring only drops its own copy. Neither a slow reader nor pressure
 * on the primary FIFO can suppress delivery to another subscriber. */
static bool distribute(const struct scene_input_event *event) {
    const uint32_t mask = event->type == SCENE_INPUT_EVENT_KEY
        ? SCENE_INPUT_KEYS : SCENE_INPUT_POINTERS;
    bool delivered = false;
    for (size_t i = 0; i < SCENE_INPUT_SUBSCRIBERS; ++i) {
        struct subscriber *s = &subscribers[i];
        if (!(s->mask & mask)) {
            continue;
        }
        struct scene_input_backlog *b = &s->backlog;
        if (b->pending == b->capacity) {
            ++b->dropped;
            continue;
        }
        s->events[(s->first + b->pending) % b->capacity] = *event;
        ++b->pending;
        delivered = true;
        if (s->waiters.head) {
            (void)scene_wait_queue_wake_one(&s->waiters);
        }
    }
    return delivered;
}

static struct event_slot *link_slots(struct event_block *block, struct event_slot *rest) {
    for (size_t i = 0; i < BLOCK_SIZE; ++i) {
        block->slots[i].next = rest;
        rest = &block->slots[i];
    }
    return rest;
}

static void release_blocks(struct event_block *block) {
    while (block != 0) {
        struct event_block *next = block->next;
        if (!scene_heap_free(block)) {
            scene_panic("Input storage ownership lost");
        }
        block = next;
    }
}

void scene_input_init(void) {
    if (capacity != 0) {
        scene_panic("Input queue already initialized");
    }
    available = link_slots(&initial, 0);
    capacity = BLOCK_SIZE;
    next_sequence = 1;
}

bool scene_input_reserve(size_t minimum) {
    if (!scene_arch_interrupts_enabled() || minimum > SCENE_INPUT_MAX_CAPACITY) {
        return false;
    }
    uint64_t state = scene_arch_interrupts_save();
    if (resizing || capacity == 0 || minimum <= capacity) {
        const bool ready = capacity != 0 && minimum <= capacity;
        scene_arch_interrupts_restore(state);
        return ready;
    }
    resizing = true;
    size_t total = capacity;
    scene_arch_interrupts_restore(state);

    struct event_block *blocks = 0;
    struct event_block *last = 0;
    struct event_slot *slots = 0;
    while (total < minimum) {
        struct event_block *block = scene_heap_allocate(
            sizeof(*block), _Alignof(struct event_block)
        );
        if (block == 0) {
            release_blocks(blocks);
            state = scene_arch_interrupts_save();
            resizing = false;
            scene_arch_interrupts_restore(state);
            return false;
        }
        if (last == 0) {
            last = block;
        }
        block->next = blocks;
        blocks = block;
        slots = link_slots(block, slots);
        total += BLOCK_SIZE;
    }

    state = scene_arch_interrupts_save();
    /* IRQs and the consumer may have changed both lists during allocation.
     * Attach to their current heads only once the entire request is ready. */
    last->next = extras;
    extras = blocks;
    last->slots[0].next = available;
    available = slots;
    capacity = total;
    pressure = pending * 4U >= capacity * 3U;
    last_activity = scene_timer_ticks();
    resizing = false;
    scene_arch_interrupts_restore(state);
    return true;
}

bool scene_input_trim(void) {
    if (!scene_arch_interrupts_enabled()) {
        return false;
    }
    uint64_t state = scene_arch_interrupts_save();
    if (pending != 0 || resizing || capacity == 0) {
        scene_arch_interrupts_restore(state);
        return false;
    }
    struct event_block *blocks = extras;
    if (blocks != 0) {
        extras = 0;
        available = link_slots(&initial, 0);
        capacity = BLOCK_SIZE;
    }
    pressure = false;
    scene_arch_interrupts_restore(state);
    release_blocks(blocks);
    return true;
}

void scene_input_maintain(void) {
    if (!scene_arch_interrupts_enabled()) {
        return;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const size_t size = capacity;
    const bool grow = pressure && size < SCENE_INPUT_MAX_CAPACITY;
    const bool idle = !pressure && size > BLOCK_SIZE && pending == 0 &&
        scene_timer_ticks() - last_activity >= QUIET_TICKS;
    /* Retry failed growth on further demand, never spin on an empty queue. */
    pressure = false;
    scene_arch_interrupts_restore(state);
    if (grow) {
        const size_t target = size > SCENE_INPUT_MAX_CAPACITY / 2U
            ? SCENE_INPUT_MAX_CAPACITY : 2U * size;
        (void)scene_input_reserve(target);
    } else if (idle) {
        (void)scene_input_trim();
    }
}

static bool push_event(struct scene_input_event *event) {
    const uint64_t state = scene_arch_interrupts_save();
    event->sequence = next_sequence;
    const bool copied = distribute(event);
    if (copied || available) {
        ++next_sequence;
    }
    if (available == 0) {
        ++dropped_events;
        primary_gap = true;
        pressure = true;
        scene_arch_interrupts_restore(state);
        return false;
    }
    struct event_slot *slot = available;
    available = slot->next;
    slot->next = 0;
    slot->event = *event;
    slot->event.gap = primary_gap;
    primary_gap = false;
    if (tail == 0) {
        head = slot;
    } else {
        tail->next = slot;
    }
    tail = slot;
    ++pending;
    if (pending * 4U >= capacity * 3U) {
        pressure = true;
    }
    (void)scene_wait_queue_wake_one(&input_waiters);
    scene_arch_interrupts_restore(state);
    return true;
}

bool scene_input_push_key(const struct scene_key_event *event) {
    if (event == 0 || event->code <= SCENE_KEY_UNKNOWN ||
        event->code >= SCENE_KEY_COUNT) {
        return false;
    }
    struct scene_input_event input_event = {
        .type = SCENE_INPUT_EVENT_KEY,
        .key = *event
    };
    return push_event(&input_event);
}

bool scene_input_push_pointer(const struct scene_pointer_event *event) {
    if (event == 0 ||
        (event->absolute && ((uint32_t)event->delta_x > UINT16_MAX ||
                             (uint32_t)event->delta_y > UINT16_MAX)) ||
        (!event->absolute && event->delta_x == 0 && event->delta_y == 0 &&
        event->wheel_delta == 0 && event->horizontal_delta == 0 &&
        event->changed_buttons == 0)) {
        return false;
    }
    struct scene_input_event input_event = {
        .type = SCENE_INPUT_EVENT_POINTER,
        .pointer = *event
    };
    return push_event(&input_event);
}

bool scene_input_pop(struct scene_input_event *event) {
    const uint64_t state = scene_arch_interrupts_save();
    if (event == 0 || head == 0) {
        scene_arch_interrupts_restore(state);
        return false;
    }
    struct event_slot *slot = head;
    *event = slot->event;
    head = slot->next;
    if (head == 0) {
        tail = 0;
        last_activity = scene_timer_ticks();
    }
    slot->next = available;
    available = slot;
    --pending;
    scene_arch_interrupts_restore(state);
    return true;
}

static bool input_available(void *context) {
    return scene_input_pop(context);
}

bool scene_input_wait(struct scene_input_event *event) {
    return scene_input_wait_until(event, SCENE_WAIT_FOREVER) == SCENE_WAIT_SATISFIED;
}

enum scene_wait_result scene_input_wait_until(
    struct scene_input_event *event, uint64_t deadline_ns
) {
    if (event == 0) {
        return SCENE_WAIT_INVALID;
    }
    return scene_thread_wait_until(&input_waiters, input_available, event, deadline_ns);
}

size_t scene_input_pending(void) {
    const uint64_t state = scene_arch_interrupts_save();
    const size_t count = pending;
    scene_arch_interrupts_restore(state);
    return count;
}

size_t scene_input_capacity(void) {
    const uint64_t state = scene_arch_interrupts_save();
    const size_t count = capacity;
    scene_arch_interrupts_restore(state);
    return count;
}

uint64_t scene_input_dropped(void) {
    const uint64_t state = scene_arch_interrupts_save();
    const uint64_t count = dropped_events;
    scene_arch_interrupts_restore(state);
    return count;
}
