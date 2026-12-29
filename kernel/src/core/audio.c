#include <scene/audio.h>
#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/memory.h>

#include "thread_internal.h"
#include "../drivers/hda.h"

/* BSP owns stream lifetimes, producer publication and DMA ring writes.
 * Producers copy into a private page before waiting for queue space. */
#define CLIENTS 8U
#define CAPACITY (8U * HDA_FRAMES)
#define GUARD (2U * HDA_FRAMES)
#define LOOKAHEAD (5U * HDA_FRAMES)

_Static_assert(SCENE_AUDIO_MAX_FRAMES == HDA_FRAMES, "Unexpected write limit");

struct voice {
    scene_pid owner;
    struct scene_wait_queue wake;
    struct scene_pcm *frames;
    unsigned head, count, volume;
    uint64_t last, start_by;
    bool draining, playing;
};

static struct hda output;
static struct voice voices[CLIENTS];
static scene_thread_id worker;
static bool online, retiring;
static uint64_t played;
static uint64_t notifications;
static uint64_t mixed_periods;

static struct voice *find(scene_pid pid) {
    for (unsigned i = 0; i < CLIENTS; ++i) {
        if (voices[i].owner == pid) {
            return voices + i;
        }
    }
    return 0;
}

static bool queued(void *context) {
    (void)context;
    for (unsigned i = 0; i < CLIENTS; ++i) {
        if (voices[i].count) {
            return true;
        }
    }
    return false;
}

static bool changed(void *context) {
    (void)context;
    return notifications != __atomic_load_n(&output.interrupts, __ATOMIC_RELAXED);
}

static int16_t clamp(int32_t value) {
    return value > INT16_MAX ? INT16_MAX : value < INT16_MIN ? INT16_MIN : (int16_t)value;
}

/* Mix at most one period without preemption. IRQ handlers only acknowledge
 * DMA progress. No allocator, user pointer or device wait enters this path. */
static bool mix(uint64_t start, uint64_t now, int32_t (*acc)[2]) {
    memset(acc, 0, HDA_FRAMES * sizeof(*acc));
    unsigned active = 0;
    for (unsigned i = 0; i < CLIENTS; ++i) {
        struct voice *v = voices + i;
        /* Give a new stream time to fill the initial lookahead. Bound the
         * delay for short writes, including clients that never call drain. */
        if (!v->count || (!v->playing && !v->draining &&
                v->count < LOOKAHEAD - GUARD && now < v->start_by)) {
            continue;
        }
        ++active;
        const unsigned count = v->count < HDA_FRAMES ? v->count : HDA_FRAMES;
        for (unsigned j = 0; j < count; ++j) {
            const struct scene_pcm sample = v->frames[(v->head + j) % CAPACITY];
            acc[j][0] += sample.left * (int32_t)v->volume / 100;
            acc[j][1] += sample.right * (int32_t)v->volume / 100;
        }
        v->head = (v->head + count) % CAPACITY;
        v->count -= count;
        v->playing = v->count != 0;
        v->last = start + count;
        (void)scene_wait_queue_wake_one(&v->wake);
    }
    if (active > 1) {
        ++mixed_periods;
    }
    struct scene_pcm *dest = output.samples + start % HDA_RING_FRAMES;
    for (unsigned i = 0; i < HDA_FRAMES; ++i) {
        dest[i] = (struct scene_pcm){clamp(acc[i][0]), clamp(acc[i][1])};
    }
    __atomic_thread_fence(__ATOMIC_RELEASE);
    return active != 0;
}

static bool pump(void) {
    int32_t sum[HDA_FRAMES][2];
    memset(output.samples, 0, HDA_RING_FRAMES * sizeof(*output.samples));
    const uint64_t base = played;
    uint64_t cursor = base + GUARD;
    uint64_t last_sound = base;
    uint32_t previous = 0;
    uint64_t last_time = scene_clock_monotonic_ns(), progress = last_time;
    if (!hda_start(&output)) {
        return false;
    }
    for (;;) {
        if (!scene_thread_preempt_disable()) {
            return false;
        }
        const uint64_t now = scene_clock_monotonic_ns();
        notifications = __atomic_load_n(&output.interrupts, __ATOMIC_RELAXED);
        uint32_t pos;
        /* Never infer a wrap count from an ambiguous cursor or overwrite
         * DMA after falling behind. A stalled device fails all producers. */
        if (!hda_position(&output, &pos) || now - last_time >= UINT64_C(280000000) ||
            now - progress >= UINT64_C(500000000)) {
            (void)scene_thread_preempt_enable();
            return false;
        }
        last_time = now;
        if (previous != pos) {
            progress = now;
            played += (pos + HDA_RING_FRAMES - previous) % HDA_RING_FRAMES;
            previous = pos;
        }
        for (unsigned i = 0; i < CLIENTS; ++i) {
            struct voice *v = voices + i;
            if (v->draining && !v->count && played >= v->last) {
                (void)scene_wait_queue_wake_one(&v->wake);
            }
        }
        const uint64_t current = played / HDA_FRAMES * HDA_FRAMES;
        if (cursor < current + HDA_FRAMES) {
            (void)scene_thread_preempt_enable();
            scene_log_line("HDA mixer missed DMA guard");
            return false;
        }
        const bool filling = cursor < current + LOOKAHEAD;
        if (filling) {
            if (mix(cursor, now, sum)) {
                last_sound = cursor + HDA_FRAMES;
            }
            cursor += HDA_FRAMES;
        }
        const bool idle = !filling && played >= last_sound + SCENE_AUDIO_RATE / 2U && !queued(0);
        if (idle) {
            /* Finish on a ring boundary in the logical timeline so the
             * first period of the next session maps back to DMA offset 0. */
            played = ((played + HDA_RING_FRAMES - 1U) / HDA_RING_FRAMES) * HDA_RING_FRAMES;
        }
        (void)scene_thread_preempt_enable();
        if (idle) {
            return hda_stop(&output);
        }
        if (!filling) {
            (void)scene_thread_wait_until(&output.changed, changed, 0, now +
                (output.msi ? UINT64_C(24000000) : UINT64_C(5000000)));
        }
    }
}

static void serve(void *context) {
    (void)context;
    for (;;) {
        if (!scene_thread_wait(&output.changed, queued, 0)) {
            continue;
        }
        if (!pump()) {
            break;
        }
    }
    const uint64_t flags = scene_arch_interrupts_save();
    online = false;
    for (unsigned i = 0; i < CLIENTS; ++i) {
        (void)scene_wait_queue_wake_all(&voices[i].wake);
    }
    scene_arch_interrupts_restore(flags);
    scene_log_line("HDA playback stopped after device error");
    if (!hda_close(&output)) {
        scene_log_line("HDA retained DMA after failed reset");
    }
    retiring = true;
}

bool scene_audio_start(void) {
    if (!scene_thread_bootstrap() || worker || output.owner) {
        return false;
    }
#if defined(SCENEOS_AUDIO_SELF_TEST)
    const size_t before = scene_heap_allocated_bytes();
    if (!hda_open(&output) || scene_pci_release(output.owner) ||
        scene_pci_msi_detach(output.owner) || scene_pci_msix_detach(output.owner) ||
        !hda_close(&output) || before != scene_heap_allocated_bytes()) {
        scene_panic("HDA ownership rollback failed");
    }
    scene_log_line("HDA reset, DMA and interrupt release verified");
#endif
    if (!hda_open(&output) ||
        !scene_thread_create_with_priority(serve, 0, SCENE_THREAD_PRIORITY_HIGH, &worker)) {
        if (!hda_close(&output)) {
            scene_log_line("HDA startup cleanup incomplete");
        }
        return false;
    }
    online = true;
    scene_log_line(output.msi ? "HDA output: MSI ready" : "HDA output: polling ready");
    return true;
}

void scene_audio_collect(void) {
    if (retiring && worker && scene_thread_reap(worker)) {
        worker = 0;
        retiring = false;
    }
}

/* Called with BSP preemption excluded, including abnormal process exit. */
void scene_audio_release(scene_pid pid) {
    struct voice *v = pid ? find(pid) : 0;
    if (v) {
        if (!scene_heap_free(v->frames)) {
            scene_panic("Lost audio queue");
        }
        *v = (struct voice){0};
    }
}

struct reservation {
    struct voice *voice;
    unsigned count;
};

static bool ready(void *context) {
    const struct reservation *r = context;
    return !online || (r->count ? r->count <= CAPACITY - r->voice->count :
        !r->voice->count && played >= r->voice->last);
}

static int64_t submit(struct voice *v, uintptr_t address, unsigned count) {
    struct scene_pcm copy[HDA_FRAMES];
    if (count && !scene_space_read(scene_space_current(), address, copy, count * sizeof(*copy))) {
        return -SCENE_EFAULT;
    }
    if (!count) {
        const uint64_t flags = scene_arch_interrupts_save();
        v->draining = true;
        (void)scene_wait_queue_wake_one(&output.changed);
        scene_arch_interrupts_restore(flags);
    }
    struct reservation request = {v, count};
    const bool ok = scene_thread_wait(&v->wake, ready, &request);
    if (!scene_thread_preempt_disable()) {
        scene_panic("Cannot protect audio submission");
    }
    const int64_t result = !online ? -SCENE_EIO : !ok ? -SCENE_ECANCELED : (int64_t)count;
    if (result > 0) {
        const unsigned offset = (v->head + v->count) % CAPACITY;
        const unsigned first = count > CAPACITY - offset ? CAPACITY - offset : count;
        memcpy(v->frames + offset, copy, first * sizeof(*copy));
        memcpy(v->frames, copy + first, (count - first) * sizeof(*copy));
        if (!v->count) {
            v->start_by = scene_clock_monotonic_ns() + UINT64_C(35000000);
        }
        v->count += count;
        (void)scene_wait_queue_wake_one(&output.changed);
    }
    v->draining = false;
    (void)scene_thread_preempt_enable();
    return result;
}

int64_t scene_audio_call(uint64_t op, uint64_t value, uint64_t count) {
    const scene_pid pid = scene_process_current();
    if (!pid || !scene_thread_can_wait() || scene_cpu_current()) {
        return -SCENE_EINVAL;
    }
    if (!scene_thread_preempt_disable()) {
        return -SCENE_EINVAL;
    }
    struct voice *v = find(pid);
    int64_t result = -SCENE_EINVAL;
    if (op == SCENE_AUDIO_CLOSE && !value && !count) {
        result = v ? 0 : -SCENE_EBADF;
        scene_audio_release(pid);
    } else if (!online) {
        result = -SCENE_ENODEV;
    } else if (op == SCENE_AUDIO_OPEN && !value && !count) {
        struct voice *slot = find(0);
        if (v || !slot) {
            result = -SCENE_EBUSY;
        } else {
            struct scene_pcm *data = scene_heap_allocate(CAPACITY * sizeof(*data), 16);
            if (data) {
                *slot = (struct voice){.owner = pid, .frames = data, .volume = 100};
                result = 0;
            } else {
                result = -SCENE_ENOMEM;
            }
        }
    } else if (!v) {
        result = -SCENE_EBADF;
    } else if (op == SCENE_AUDIO_VOLUME && value <= 100 && !count) {
        v->volume = (unsigned)value;
        result = 0;
    } else if ((op == SCENE_AUDIO_DRAIN && !value && !count) ||
            (op == SCENE_AUDIO_WRITE && count && count <= HDA_FRAMES)) {
        (void)scene_thread_preempt_enable();
        return submit(v, value, (unsigned)count);
    }
    (void)scene_thread_preempt_enable();
    return result;
}

#if defined(SCENEOS_AUDIO_SELF_TEST)
void scene_test_audio_results(void) {
    for (unsigned i = 0; i < CLIENTS; ++i) {
        if (voices[i].owner) {
            scene_panic("Leaked audio stream");
        }
    }
    scene_log_u64("Audio periods with concurrent producers: ", mixed_periods);
    scene_log_u64("HDA completion interrupts: ", __atomic_load_n(&output.interrupts, __ATOMIC_RELAXED));
    scene_log_line("All audio queues reclaimed");
}
#endif
