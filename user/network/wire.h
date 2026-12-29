#ifndef SCENE_NETWORK_WIRE_H
#define SCENE_NETWORK_WIRE_H

#include <scene.h>

#define SECOND UINT64_C(1000000000)

static inline uint16_t get16(const uint8_t *p) {
    return (uint16_t)(((unsigned)p[0] << 8) | p[1]);
}

static inline uint32_t get32(const uint8_t *p) {
    return ((uint32_t)get16(p) << 16) | get16(p + 2);
}

static inline void put16(uint8_t *p, uint16_t n) {
    p[0] = (uint8_t)(n >> 8);
    p[1] = (uint8_t)n;
}

static inline void put32(uint8_t *p, uint32_t n) {
    put16(p, (uint16_t)(n >> 16));
    put16(p + 2, (uint16_t)n);
}

static inline uint64_t clock_ns(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
}

#endif
