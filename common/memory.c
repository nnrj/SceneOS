#include <scene/memory.h>
#include <stdint.h>

int memcmp(const void *a, const void *b, size_t size) {
    const unsigned char *x = a;
    const unsigned char *y = b;
    for (size_t i = 0; i < size; ++i) {
        if (x[i] != y[i]) {
            return x[i] - y[i];
        }
    }
    return 0;
}

void *memmove(void *dst, const void *src, size_t size) {
    const uintptr_t dest = (uintptr_t)dst;
    const uintptr_t source = (uintptr_t)src;
    if (dest == source || !size) {
        return dst;
    }
    if ((dest < source ? source - dest : dest - source) >= size) {
        return memcpy(dst, src, size);
    }
    unsigned char *out = dst;
    const unsigned char *in = src;
    if (dest < source) {
        for (size_t i = 0; i < size; ++i) {
            out[i] = in[i];
        }
    } else {
        while (size != 0) {
            --size;
            out[size] = in[size];
        }
    }
    return dst;
}
