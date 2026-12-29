#ifndef SCENE_CORE_CLOCK_MATH_H
#define SCENE_CORE_CLOCK_MATH_H

#include <scene/clock.h>

#define SCENE_MINIMUM_TSC_HZ UINT64_C(1000000)
#define SCENE_MAXIMUM_TSC_HZ UINT64_C(10000000000)
#define SCENE_PARTS_PER_MILLION UINT64_C(1000000)

#define SCENE_NS_PER_SECOND UINT64_C(1000000000)

/* Do the final addition separately: the last partial second can overflow
 * even when seconds times a billion fits. Frequencies never exceed 10 GHz. */
static inline uint64_t scene_clock_to_ns(uint64_t ticks, uint64_t hz) {
    const uint64_t seconds = ticks / hz;
    const uint64_t fraction = ticks % hz * SCENE_NS_PER_SECOND / hz;
    if (seconds > (UINT64_MAX - fraction) / SCENE_NS_PER_SECOND) {
        return UINT64_MAX;
    }
    return seconds * SCENE_NS_PER_SECOND + fraction;
}

/* The AP sample was taken between the two ordered BSP reads. Keep the
 * shortest interval, preserving zero correction if it is consistent. */
static inline bool scene_clock_sample(struct scene_clock_cpu_sync *best,
        uint64_t start, uint64_t remote, uint64_t end) {
    if (end < start || end - start >= best->round_trip_ticks) {
        return false;
    }
    const uint64_t middle = start + (end - start) / 2U;
    const uint64_t delta = remote > middle ? remote - middle : middle - remote;
    if (delta > INT64_MAX) {
        return false;
    }
    best->round_trip_ticks = end - start;
    best->correction_ticks = remote >= start && remote <= end ? 0 :
        (remote > middle ? -(int64_t)delta : (int64_t)delta);
    return true;
}

static inline uint64_t scene_clock_elapsed(uint64_t now, int64_t correction, uint64_t origin) {
    if (correction >= 0) {
        const uint64_t amount = (uint64_t)correction;
        now = now > UINT64_MAX - amount ? UINT64_MAX : now + amount;
    } else {
        const uint64_t amount = 0U - (uint64_t)correction;
        now = now > amount ? now - amount : 0;
    }
    return now > origin ? now - origin : 0;
}

static inline uint64_t scene_clock_publish(uint64_t *floor, uint64_t value) {
    uint64_t prior = __atomic_load_n(floor, __ATOMIC_RELAXED);
    while (prior < value) {
        if (__atomic_compare_exchange_n(floor, &prior, value, false,
                __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            return value;
        }
    }
    return prior;
}

static inline void scene_clock_evaluate_tsc(
    struct scene_clock_diagnostics *diagnostics
) {
    const uint64_t reported = diagnostics->tsc_reported_hz;
    const uint64_t measured = diagnostics->tsc_measured_hz;
    diagnostics->tsc_deviation_ppm = 0;
    if (reported == 0) {
        diagnostics->tsc_check = SCENE_CLOCK_TSC_UNAVAILABLE;
    } else if (reported < SCENE_MINIMUM_TSC_HZ ||
        reported > SCENE_MAXIMUM_TSC_HZ ||
        (measured != 0 && (measured < SCENE_MINIMUM_TSC_HZ ||
            measured > SCENE_MAXIMUM_TSC_HZ))) {
        diagnostics->tsc_check = SCENE_CLOCK_TSC_INVALID;
    } else if (measured == 0) {
        diagnostics->tsc_check = SCENE_CLOCK_TSC_UNMEASURED;
    } else {
        const uint64_t difference = measured >= reported
            ? measured - reported : reported - measured;
        /* Supported frequency bounds keep both products within uint64_t. */
        const uint64_t scaled = difference * SCENE_PARTS_PER_MILLION;
        diagnostics->tsc_deviation_ppm = scaled / reported;
        /* Compare before rounding ppm so a just-outside value is rejected. */
        diagnostics->tsc_check =
            scaled <= reported * SCENE_CLOCK_TSC_TOLERANCE_PPM
                ? SCENE_CLOCK_TSC_MATCH : SCENE_CLOCK_TSC_MISMATCH;
    }
}

#endif
