#include <scene/arch.h>
#include <scene/boot.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/log.h>
#include <scene/timer.h>

#include <stdbool.h>
#include <stdint.h>

#include "clock_math.h"
#include "clock_internal.h"

static uint64_t counter_origin;
static uint64_t counter_frequency_hz;
static bool using_hpet;
static bool clock_ready;
static struct scene_clock_diagnostics clock_diagnostics;

static uint64_t published_ns;
static struct scene_clock_cpu_sync cpu_sync[SCENE_BOOT_MAX_CPUS];
static size_t synchronized_count;

#define SYNC_ROUNDS 16U

struct clock_exchange {
    uint64_t sample;
    unsigned reply;
};

struct clock_survey {
    unsigned request;
    struct clock_exchange cpus[SCENE_BOOT_MAX_CPUS];
};

/* These are the first jobs run after AP startup. Sample on each local
 * processor, then publish the corrections after all jobs join. In particular,
 * no normal AP clock reads are allowed to race calibration. */
static void sample_counters(size_t index, void *context) {
    struct clock_survey *survey = context;
    if (index) {
        struct clock_exchange *cpu = &survey->cpus[index];
        for (unsigned n = 1; n <= SYNC_ROUNDS; ++n) {
            while (__atomic_load_n(&survey->request, __ATOMIC_ACQUIRE) != n) {
                scene_arch_cpu_relax();
            }
            cpu->sample = scene_arch_timestamp_counter();
            __atomic_store_n(&cpu->reply, n, __ATOMIC_RELEASE);
        }
        return;
    }
    const size_t count = scene_cpu_count();
    const uint64_t deadline = scene_clock_monotonic_ns() + UINT64_C(2000000000);
    for (unsigned n = 1; n <= SYNC_ROUNDS; ++n) {
        const uint64_t start = scene_arch_timestamp_counter();
        __atomic_store_n(&survey->request, n, __ATOMIC_RELEASE);
        for (size_t i = 1; i < count; ++i) {
            struct clock_exchange *cpu = &survey->cpus[i];
            while (__atomic_load_n(&cpu->reply, __ATOMIC_ACQUIRE) != n) {
                if (scene_clock_monotonic_ns() >= deadline) {
                    scene_panic("CPU clock survey timeout");
                }
                scene_arch_cpu_relax();
            }
            const uint64_t end = scene_arch_timestamp_counter();
            (void)scene_clock_sample(&cpu_sync[i], start, cpu->sample, end);
        }
    }
}

bool scene_clock_join_cpus(void) {
    const size_t count = scene_cpu_count();
    if (!clock_ready || synchronized_count || scene_cpu_current() != 0) {
        return false;
    }
    if (!using_hpet && count > 1) {
        for (size_t i = 1; i < count; ++i) {
            cpu_sync[i].round_trip_ticks = UINT64_MAX;
        }
        struct clock_survey survey = {0};
        if (!scene_cpu_run_all(sample_counters, &survey)) {
            return false;
        }
        for (size_t i = 1; i < count; ++i) {
            if (cpu_sync[i].round_trip_ticks == UINT64_MAX) {
                return false;
            }
        }
    }
    __atomic_store_n(&synchronized_count, count, __ATOMIC_RELEASE);
    return true;
}

bool scene_clock_get_cpu_sync(size_t index, struct scene_clock_cpu_sync *info) {
    if (!info || index >= __atomic_load_n(&synchronized_count, __ATOMIC_ACQUIRE)) {
        return false;
    }
    *info = cpu_sync[index];
    return true;
}

static bool calibrate_tsc(
    uint64_t calibration_ticks,
    uint64_t *frequency_hz,
    uint64_t *origin
) {
    const uint64_t timer_frequency = scene_timer_frequency();
    if (calibration_ticks < 2U || timer_frequency == 0 ||
        calibration_ticks > UINT64_C(1000) ||
        !scene_timer_wait_ticks(1U)) {
        return false;
    }

    const uint64_t initial_tick = scene_timer_ticks();
    const uint64_t initial_counter = scene_arch_timestamp_counter();
    if (!scene_timer_wait_ticks(calibration_ticks)) {
        return false;
    }
    const uint64_t final_counter = scene_arch_timestamp_counter();
    const uint64_t elapsed_ticks = scene_timer_ticks() - initial_tick;
    const uint64_t elapsed_counter = final_counter - initial_counter;
    if (elapsed_ticks == 0 ||
        elapsed_counter > UINT64_MAX / timer_frequency) {
        return false;
    }

    const uint64_t frequency =
        elapsed_counter * timer_frequency / elapsed_ticks;
    if (frequency < SCENE_MINIMUM_TSC_HZ ||
        frequency > SCENE_MAXIMUM_TSC_HZ) {
        return false;
    }

    *origin = final_counter;
    *frequency_hz = frequency;
    return true;
}

bool scene_clock_init(
    const struct scene_boot_info *boot_info,
    uint64_t calibration_ticks
) {
    clock_ready = false;
    using_hpet = false;
    counter_origin = 0;
    counter_frequency_hz = 0;
    clock_diagnostics = (struct scene_clock_diagnostics){
        .tsc_reported_hz = scene_arch_timestamp_counter_frequency_hz(),
        .tsc_invariant = scene_arch_timestamp_counter_invariant()
    };

#if !defined(SCENEOS_FORCE_TSC_CLOCK)
    if (scene_arch_hpet_init(boot_info)) {
        const uint64_t frequency = scene_arch_hpet_frequency_hz();
        if (frequency != 0 && frequency <= SCENE_MAXIMUM_TSC_HZ) {
            using_hpet = true;
            counter_frequency_hz = frequency;
        }
    }
#else
    (void)boot_info;
#endif

    uint64_t tsc_origin = 0;
    const bool calibrated = calibrate_tsc(
        calibration_ticks, &clock_diagnostics.tsc_measured_hz, &tsc_origin
    );
    scene_clock_evaluate_tsc(&clock_diagnostics);
    if (using_hpet) {
        /* A failed diagnostic must not disable a working HPET source. */
        counter_origin = scene_arch_hpet_counter();
    } else {
        if (!calibrated) {
            return false;
        }
        counter_origin = tsc_origin;
        /* CPUID is diagnostic only; keep the measured fallback frequency. */
        counter_frequency_hz = clock_diagnostics.tsc_measured_hz;
    }
    clock_ready = true;
    return true;
}

bool scene_clock_ready(void) {
    return clock_ready;
}

const char *scene_clock_source_name(void) {
    return using_hpet ? "HPET" : "calibrated TSC";
}

bool scene_clock_source_stable(void) {
    return using_hpet || clock_diagnostics.tsc_invariant;
}

uint64_t scene_clock_source_frequency_hz(void) {
    return counter_frequency_hz;
}

bool scene_clock_get_diagnostics(struct scene_clock_diagnostics *diagnostics) {
    if (!clock_ready || diagnostics == 0) {
        return false;
    }
    *diagnostics = clock_diagnostics;
    return true;
}

const char *scene_clock_tsc_check_name(void) {
    switch (clock_diagnostics.tsc_check) {
        case SCENE_CLOCK_TSC_UNAVAILABLE: return "unavailable";
        case SCENE_CLOCK_TSC_INVALID: return "invalid frequency";
        case SCENE_CLOCK_TSC_UNMEASURED: return "unmeasured";
        case SCENE_CLOCK_TSC_MATCH: return "within tolerance";
        case SCENE_CLOCK_TSC_MISMATCH: return "mismatch";
    }
    return "unknown";
}

uint64_t scene_clock_monotonic_ns(void) {
    if (!clock_ready) {
        return 0;
    }

    uint64_t elapsed;
    if (using_hpet) {
        elapsed = scene_clock_elapsed(scene_arch_hpet_counter(), 0, counter_origin);
    } else {
        /* A preemption here must not combine one CPU's sample with another
         * CPU's correction. Keep the conversion outside the IF-clear span. */
        const uint64_t state = scene_arch_interrupts_save();
        const int64_t correction = cpu_sync[scene_cpu_current()].correction_ticks;
        const uint64_t raw = scene_arch_timestamp_counter();
        scene_arch_interrupts_restore(state);
        elapsed = scene_clock_elapsed(raw, correction, counter_origin);
    }
    return scene_clock_publish(&published_ns, scene_clock_to_ns(elapsed, counter_frequency_hz));
}
