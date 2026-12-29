#ifndef SCENE_LOADER_TLS_H
#define SCENE_LOADER_TLS_H

#include <stdint.h>
#include <stddef.h>

#define MODULE_LIMIT 16U
#define STATIC_TLS_SIZE (64U * 1024U)

struct tls_block {
    uint8_t *base;
    size_t size;
};

struct thread_control {
    uintptr_t self;
    struct tls_block modules[MODULE_LIMIT];
};

_Static_assert(sizeof(struct thread_control) <= 4096, "TLS control exceeds thread pointer page");

static inline struct thread_control *thread_control(void) {
    return __builtin_thread_pointer();
}

#endif
