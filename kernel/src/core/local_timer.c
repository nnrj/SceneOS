#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/local_timer.h>
#include <scene/timer.h>

#include "local_timer_internal.h"
#include "local_timer_math.h"

static uint64_t counter_frequency;
static uint32_t last_reload;
static volatile uint64_t delivered_interrupts;
static volatile enum scene_local_timer_mode timer_mode;
static bool ready;
static bool calibrated_with_hpet;
static bool always_running;
static volatile bool scheduler_owned;
static volatile bool idle_armed;
static volatile bool restart_pending;
static uint32_t periodic_count;
static volatile uint64_t last_progress;
static volatile uint64_t scheduler_ticks;
static volatile uint64_t idle_wakeups;
static volatile uint64_t fallbacks;

/* Four missed 100 Hz periods. The compatibility PIT stays live so a
 * stationary local counter cannot leave a busy worker running forever. */
#define WATCHDOG_NS UINT64_C(40000000)

static uint64_t reference_counter(bool hpet) {
    return hpet ? scene_arch_hpet_counter() : scene_timer_ticks();
}

bool scene_local_timer_init(uint64_t calibration_ticks) {
    if (scene_cpu_current() != 0 || ready ||
        !scene_arch_local_timer_available() || !scene_clock_ready() ||
        !scene_arch_interrupts_enabled() || calibration_ticks < 2U ||
        calibration_ticks > 16U || !scene_timer_wait_ticks(1U)) {
        return false;
    }
    const bool hpet = scene_arch_hpet_ready();
    const uint64_t reference_hz = hpet
        ? scene_arch_hpet_frequency_hz() : scene_timer_frequency();
    uint64_t state = scene_arch_interrupts_save();
    const bool started = scene_arch_local_timer_configure(
        UINT32_MAX, false, true
    );
    const uint64_t reference_start = reference_counter(hpet);
    const uint32_t initial_count = scene_arch_local_timer_current_count();
    scene_arch_interrupts_restore(state);
    if (!started) {
        return false;
    }
    if (!scene_timer_wait_ticks(calibration_ticks)) {
        scene_local_timer_stop();
        return false;
    }
    state = scene_arch_interrupts_save();
    const uint32_t final_count = scene_arch_local_timer_current_count();
    const uint64_t reference_end = reference_counter(hpet);
    scene_arch_local_timer_stop();
    scene_arch_interrupts_restore(state);
    if (reference_end <= reference_start ||
        !scene_local_timer_measure_frequency(
            initial_count, final_count, reference_end - reference_start,
            reference_hz, &counter_frequency
        )) {
        return false;
    }
    calibrated_with_hpet = hpet;
    always_running = scene_arch_local_timer_always_running();
    ready = true;
    return true;
}

bool scene_local_timer_ready(void) {
    return ready;
}

static bool arm_timer(uint32_t count, enum scene_local_timer_mode mode) {
    const uint64_t state = scene_arch_interrupts_save();
    if (scene_cpu_current() != 0 || scheduler_owned ||
        !ready || timer_mode != SCENE_LOCAL_TIMER_STOPPED ||
        !scene_arch_local_timer_configure(
            count, mode == SCENE_LOCAL_TIMER_PERIODIC, false
        )) {
        scene_arch_interrupts_restore(state);
        return false;
    }
    last_reload = count;
    timer_mode = mode;
    scene_arch_interrupts_restore(state);
    return true;
}

bool scene_local_timer_start_one_shot(uint64_t delay_ns) {
    uint32_t count;
    return ready && scene_local_timer_one_shot_count(
        counter_frequency, delay_ns, &count
    ) && arm_timer(count, SCENE_LOCAL_TIMER_ONE_SHOT);
}

bool scene_local_timer_start_periodic(uint32_t frequency_hz) {
    uint32_t count;
    return ready && scene_local_timer_periodic_count(
        counter_frequency, frequency_hz, &count
    ) && arm_timer(count, SCENE_LOCAL_TIMER_PERIODIC);
}

void scene_local_timer_stop(void) {
    const uint64_t state = scene_arch_interrupts_save();
    if (scene_cpu_current() == 0 && !scheduler_owned) {
        timer_mode = SCENE_LOCAL_TIMER_STOPPED;
        scene_arch_local_timer_stop();
    }
    scene_arch_interrupts_restore(state);
}

bool scene_local_timer_get_info(struct scene_local_timer_info *info) {
    if (!ready || info == 0 || scene_cpu_current() != 0) {
        return false;
    }
    const uint64_t state = scene_arch_interrupts_save();
    *info = (struct scene_local_timer_info){
        .counter_frequency_hz = counter_frequency,
        .interrupts = delivered_interrupts,
        .reload_count = last_reload,
        .mode = timer_mode,
        .calibrated_with_hpet = calibrated_with_hpet,
        .always_running = always_running,
        .scheduler_owned = scheduler_owned,
        .scheduler_ticks = scheduler_ticks,
        .idle_wakeups = idle_wakeups,
        .fallbacks = fallbacks
    };
    scene_arch_interrupts_restore(state);
    return true;
}

static void release_timer(void) {
    scene_arch_local_timer_stop();
    timer_mode = SCENE_LOCAL_TIMER_STOPPED;
    restart_pending = false;
    idle_armed = false;
    scheduler_owned = false;
}

static bool start_periodic(void) {
    if (!scene_arch_local_timer_configure(periodic_count, true, false)) {
        return false;
    }
    timer_mode = SCENE_LOCAL_TIMER_PERIODIC;
    last_reload = periodic_count;
    last_progress = scene_clock_monotonic_ns();
    restart_pending = false;
    return true;
}

bool scene_local_timer_owned(void) {
    return scheduler_owned;
}

bool scene_local_timer_claim(bool enable) {
    if (scene_cpu_current() != 0 || !ready || scheduler_owned == enable) {
        return false;
    }
    if (!enable) {
        release_timer();
        return true;
    }
    if (timer_mode != SCENE_LOCAL_TIMER_STOPPED ||
        !scene_local_timer_periodic_count(counter_frequency, scene_timer_frequency(),
            &periodic_count) ||
        !start_periodic()) {
        return false;
    }
    scheduler_owned = true;
    return true;
}

/* A late event can be queued between the stop and a new arm. Drain it
 * without charging a slice and restart after EOI. PIT remains a watchdog. */
static void resume_periodic(void) {
    if (!start_periodic()) {
        restart_pending = true;
        timer_mode = SCENE_LOCAL_TIMER_STOPPED;
    }
}

void scene_local_timer_begin_idle(uint64_t deadline_ns) {
    if (!scheduler_owned || restart_pending || deadline_ns == UINT64_MAX ||
        scene_arch_local_timer_pending()) {
        return;
    }
    const uint64_t now = scene_clock_monotonic_ns();
    const uint64_t delay = deadline_ns > now ? deadline_ns - now : 1U;
    uint32_t count;
    if (!scene_local_timer_one_shot_count(counter_frequency, delay, &count)) {
        return;
    }
    scene_arch_local_timer_stop();
    if (!scene_arch_local_timer_configure(count, false, false)) {
        resume_periodic();
        return;
    }
    last_reload = count;
    timer_mode = SCENE_LOCAL_TIMER_ONE_SHOT;
    idle_armed = true;
}

void scene_local_timer_end_idle(void) {
    if (idle_armed) {
        idle_armed = false;
        scene_arch_local_timer_stop();
        resume_periodic();
    }
}

bool scene_local_timer_on_interrupt(void) {
    if (timer_mode == SCENE_LOCAL_TIMER_STOPPED) {
        return false;
    }
    ++delivered_interrupts;
    if (timer_mode == SCENE_LOCAL_TIMER_ONE_SHOT) {
        timer_mode = SCENE_LOCAL_TIMER_STOPPED;
        if (idle_armed) {
            ++idle_wakeups;
        }
        return false;
    }
    if (scheduler_owned) {
        last_progress = scene_clock_monotonic_ns();
        ++scheduler_ticks;
        return true;
    }
    return false;
}

void scene_local_timer_after_eoi(void) {
    if (restart_pending) {
        resume_periodic();
    }
}

bool scene_local_timer_accept_pit(void) {
    if (!scheduler_owned) {
        return true;
    }
    if (idle_armed) {
        return false;
    }
    if (restart_pending && !scene_arch_local_timer_pending()) {
        resume_periodic();
    }
    if (scene_clock_monotonic_ns() - last_progress >= WATCHDOG_NS &&
        !scene_arch_local_timer_pending()) {
        release_timer();
        ++fallbacks;
        return true;
    }
    return false;
}
