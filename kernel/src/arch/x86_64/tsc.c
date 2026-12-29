#include <scene/arch.h>

#include "cpuid.h"
#include "tsc.h"

uint64_t scene_arch_timestamp_counter(void) {
    uint32_t low;
    uint32_t high;
    __asm__ volatile ("lfence; rdtsc; lfence" : "=a"(low), "=d"(high) : : "memory");
    return ((uint64_t)high << 32U) | low;
}

bool scene_arch_local_timer_always_running(void) {
    return read_cpuid(0).eax >= 6U && (read_cpuid(6U).eax & (1U << 2U)) != 0;
}

bool scene_arch_timestamp_counter_invariant(void) {
    if (read_cpuid(0x80000000U).eax < 0x80000007U) {
        return false;
    }
    return (read_cpuid(0x80000007U).edx & (1U << 8U)) != 0;
}

uint64_t scene_arch_timestamp_counter_frequency_hz(void) {
    const uint32_t maximum_leaf = read_cpuid(0).eax;
    if (maximum_leaf < 0x15U) {
        return 0;
    }
    const struct cpuid_result ratio = read_cpuid(0x15U);
    return scene_x86_tsc_frequency_from_cpuid(
        maximum_leaf, ratio.eax, ratio.ebx, ratio.ecx
    );
}
