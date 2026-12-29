#ifndef SCENE_X86_CPUID_H
#define SCENE_X86_CPUID_H

#include <stdint.h>

struct cpuid_result {
    uint32_t eax;
    uint32_t ebx;
    uint32_t ecx;
    uint32_t edx;
};

static inline struct cpuid_result read_cpuid(uint32_t leaf) {
    struct cpuid_result result;
    __asm__ volatile (
        "cpuid"
        : "=a"(result.eax), "=b"(result.ebx),
          "=c"(result.ecx), "=d"(result.edx)
        : "a"(leaf), "c"(0U)
    );
    return result;
}

static inline unsigned x86_physical_bits(void) {
    return read_cpuid(0x80000000U).eax >= 0x80000008U ?
        read_cpuid(0x80000008U).eax & 255U : 36U;
}

#endif
