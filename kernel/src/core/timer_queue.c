#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/timer_queue.h>

struct timer_entry {
    uint64_t deadline_ns;
    scene_timer_id id;
    scene_timer_callback callback;
    void *context;
};

/* Each slot supplies two independent arrays. The entry stays at its ID's
 * index until removed, while order[] is the packed min-heap of pointers.
 * Swapping two positions therefore never invalidates a cancellation ID. */
struct timer_slot {
    struct timer_entry entry;
    size_t position_or_next;
    struct timer_slot *order;
};

/* The low bits locate the slot. Each insertion gets a new higher part,
 * including after a segment is freed and later allocated at the same index. */
#define INDEX_BITS 20U
#define ID_STRIDE (UINT64_C(1) << INDEX_BITS)
#define INITIAL SCENE_TIMER_INITIAL_CAPACITY
_Static_assert(INITIAL > 0 && (INITIAL & (INITIAL - 1U)) == 0, "Timer segment alignment");
_Static_assert(INITIAL + SCENE_HEAP_CAPACITY / sizeof(struct timer_slot) < ID_STRIDE,
    "Timer ID needs more index bits");

struct segment {
    struct timer_slot *slots;
    size_t first;
    size_t length;
    size_t live;
    size_t created;
    size_t free_head;
};

static struct timer_slot initial_slots[INITIAL];
static struct segment segments[INDEX_BITS + 1U];
static size_t segment_count;
static size_t capacity;
static size_t timer_count;
static scene_timer_id next_serial;

/* Segments cover [0,32), [32,64), [64,128), ... . No live array is ever
 * copied under CLI, and no slot address changes when the queue grows. */
static struct segment *segment_for(size_t index) {
    const unsigned long long group = index / INITIAL;
    const unsigned number = group == 0 ? 0 : 64U - (unsigned)__builtin_clzll(group);
    return &segments[number];
}

static struct timer_slot **order_at(size_t position) {
    struct segment *segment = segment_for(position);
    return &segment->slots[position - segment->first].order;
}

static struct timer_slot *take_slot(void) {
    for (size_t i = 0; i < segment_count; ++i) {
        struct segment *segment = &segments[i];
        if (segment->live == segment->length) {
            continue;
        }
        size_t index = segment->free_head;
        if (index == SIZE_MAX) {
            index = segment->created++;
        } else {
            segment->free_head = segment->slots[index].position_or_next;
        }
        ++segment->live;
        struct timer_slot *slot = &segment->slots[index];
        slot->entry.id = next_serial | (segment->first + index);
        next_serial += ID_STRIDE;
        return slot;
    }
    scene_panic("Timer segment accounting mismatch");
}

static void release_block(void *block) {
    if (!scene_heap_free(block)) {
        scene_panic("Timer segment ownership lost");
    }
}

/* An IRQ can remove entries but never frees storage. A normal cancellation
 * or the next idle dispatch also collects empty segments left by IRQs. */
static void trim_segments(void) {
    if (!scene_arch_interrupts_enabled()) {
        return;
    }
    for (;;) {
        const uint64_t state = scene_arch_interrupts_save();
        if (segment_count <= 1U || segments[segment_count - 1U].live != 0) {
            scene_arch_interrupts_restore(state);
            return;
        }
        /* All live slots fit in preceding segments, hence so does order[]. */
        struct segment *last = &segments[--segment_count];
        struct timer_slot *block = last->slots;
        capacity = last->first;
        *last = (struct segment){0};
        scene_arch_interrupts_restore(state);
        release_block(block);
    }
}

static bool earlier(size_t left, size_t right) {
    const struct timer_entry *a = &(*order_at(left))->entry;
    const struct timer_entry *b = &(*order_at(right))->entry;
    return a->deadline_ns < b->deadline_ns ||
        (a->deadline_ns == b->deadline_ns && a->id < b->id);
}

static void place(size_t position, struct timer_slot *slot) {
    *order_at(position) = slot;
    slot->position_or_next = position;
}

static void swap_positions(size_t a, size_t b) {
    struct timer_slot *slot = *order_at(a);
    place(a, *order_at(b));
    place(b, slot);
}

static void sift_up(size_t index) {
    while (index != 0) {
        const size_t parent = (index - 1U) / 2U;
        if (!earlier(index, parent)) {
            break;
        }
        swap_positions(index, parent);
        index = parent;
    }
}

static void sift_down(size_t index) {
    for (;;) {
        const size_t left = index * 2U + 1U;
        const size_t right = left + 1U;
        size_t earliest = index;
        if (left < timer_count && earlier(left, earliest)) {
            earliest = left;
        }
        if (right < timer_count && earlier(right, earliest)) {
            earliest = right;
        }
        if (earliest == index) {
            return;
        }
        swap_positions(index, earliest);
        index = earliest;
    }
}

static struct timer_entry remove_slot(struct timer_slot *slot) {
    const struct timer_entry removed = slot->entry;
    const size_t index = slot->position_or_next;
    --timer_count;
    if (index != timer_count) {
        place(index, *order_at(timer_count));
        if (index != 0 && earlier(index, (index - 1U) / 2U)) {
            sift_up(index);
        } else {
            sift_down(index);
        }
    }
    *order_at(timer_count) = 0;
    struct segment *segment = segment_for(removed.id & (ID_STRIDE - 1U));
    slot->entry = (struct timer_entry){0};
    slot->position_or_next = segment->free_head;
    segment->free_head = (size_t)(slot - segment->slots);
    --segment->live;
    return removed;
}

void scene_timer_queue_init(void) {
    segments[0] = (struct segment){
        .slots = initial_slots, .length = INITIAL, .free_head = SIZE_MAX
    };
    segment_count = 1;
    capacity = INITIAL;
    timer_count = 0;
    next_serial = ID_STRIDE;
}

bool scene_timer_schedule_at(
    uint64_t deadline_ns,
    scene_timer_callback callback,
    void *context,
    scene_timer_id *timer_id
) {
    if (!scene_clock_ready() || callback == 0 || timer_id == 0) {
        return false;
    }
    const bool can_grow = scene_arch_interrupts_enabled();
    uint64_t state = scene_arch_interrupts_save();
    struct timer_slot *block = 0;
    while (timer_count == capacity && next_serial != 0) {
        const size_t old = capacity;
        scene_arch_interrupts_restore(state);
        if (!can_grow || old > ID_STRIDE / 2U) {
            return false;
        }
        block = scene_heap_allocate(old * sizeof(*block), _Alignof(struct timer_slot));
        state = scene_arch_interrupts_save();
        /* A preempting worker or IRQ may have made room in the meantime. */
        if (timer_count < capacity || next_serial == 0) {
            break;
        }
        if (old == capacity) {
            if (block == 0) {
                scene_arch_interrupts_restore(state);
                return false;
            }
            segments[segment_count++] = (struct segment){
                .slots = block, .first = old, .length = old, .free_head = SIZE_MAX
            };
            capacity += old;
            block = 0;
        } else {
            scene_arch_interrupts_restore(state);
            if (block != 0) {
                release_block(block);
                block = 0;
            }
            state = scene_arch_interrupts_save();
        }
    }
    const bool ok = next_serial != 0;
    if (ok) {
        struct timer_slot *slot = take_slot();
        slot->entry.deadline_ns = deadline_ns;
        slot->entry.callback = callback;
        slot->entry.context = context;
        *timer_id = slot->entry.id;
        place(timer_count, slot);
        sift_up(timer_count);
        ++timer_count;
    }
    scene_arch_interrupts_restore(state);
    if (block != 0) {
        release_block(block);
    }
    return ok;
}

bool scene_timer_schedule_after(
    uint64_t delay_ns,
    scene_timer_callback callback,
    void *context,
    scene_timer_id *timer_id
) {
    const uint64_t now = scene_clock_monotonic_ns();
    if (!scene_clock_ready() || delay_ns > UINT64_MAX - now) {
        return false;
    }
    return scene_timer_schedule_at(now + delay_ns, callback, context, timer_id);
}

bool scene_timer_cancel(scene_timer_id timer_id) {
    const uint64_t state = scene_arch_interrupts_save();
    const size_t index = timer_id & (ID_STRIDE - 1U);
    bool found = false;
    if (timer_id != 0 && index < capacity) {
        struct segment *segment = segment_for(index);
        const size_t offset = index - segment->first;
        if (offset < segment->created && segment->slots[offset].entry.id == timer_id) {
            (void)remove_slot(&segment->slots[offset]);
            found = true;
        }
    }
    scene_arch_interrupts_restore(state);
    if (found) {
        trim_segments();
    }
    return found;
}

static bool root_due(void) {
    return timer_count != 0 && initial_slots[0].order->entry.deadline_ns <= scene_clock_monotonic_ns();
}

bool scene_timer_next_deadline(uint64_t *deadline_ns) {
    if (deadline_ns == 0) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    const bool present = timer_count != 0;
    if (present) {
        *deadline_ns = initial_slots[0].order->entry.deadline_ns;
    }
    scene_arch_interrupts_restore(state);
    return present;
}

bool scene_timer_due(void) {
    const uint64_t state = scene_arch_interrupts_save();
    const bool due = root_due();
    scene_arch_interrupts_restore(state);
    return due;
}

size_t scene_timer_run_due_limit(size_t limit) {
    if (!scene_arch_interrupts_enabled()) {
        return 0;
    }
    size_t callbacks_run = 0;
    while (callbacks_run < limit) {
        const uint64_t state = scene_arch_interrupts_save();
        if (!root_due()) {
            scene_arch_interrupts_restore(state);
            break;
        }
        const struct timer_entry entry = remove_slot(initial_slots[0].order);
        scene_arch_interrupts_restore(state);
        entry.callback(entry.context);
        ++callbacks_run;
    }
    trim_segments();
    return callbacks_run;
}

size_t scene_timer_run_due(void) {
    return scene_timer_run_due_limit(SIZE_MAX);
}

size_t scene_timer_pending(void) {
    const uint64_t state = scene_arch_interrupts_save();
    const size_t pending = timer_count;
    scene_arch_interrupts_restore(state);
    return pending;
}

size_t scene_timer_capacity(void) {
    const uint64_t state = scene_arch_interrupts_save();
    const size_t result = capacity;
    scene_arch_interrupts_restore(state);
    return result;
}
