#include <stdint.h>
#include <string.h>

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n] != 0) {
        ++n;
    }
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a != 0 && *a == *b) {
        ++a;
        ++b;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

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

void *memcpy(void *dst, const void *src, size_t size) {
    unsigned char *out = dst;
    const unsigned char *in = src;
    for (size_t i = 0; i < size; ++i) {
        out[i] = in[i];
    }
    return dst;
}

void *memmove(void *dst, const void *src, size_t size) {
    if ((uintptr_t)dst <= (uintptr_t)src) {
        return memcpy(dst, src, size);
    }
    unsigned char *out = dst;
    const unsigned char *in = src;
    while (size != 0) {
        --size;
        out[size] = in[size];
    }
    return dst;
}

void *memset(void *dst, int value, size_t size) {
    unsigned char *out = dst;
    for (size_t i = 0; i < size; ++i) {
        out[i] = (unsigned char)value;
    }
    return dst;
}
