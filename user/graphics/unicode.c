#include <unicode.h>

/* The generated data is part of the read-only executable image. */
struct triple { uint32_t a, b, c; };
#include "../../third_party/text/unicode.h"

#define COUNT(x) (sizeof(x) / sizeof(*(x)))
#define S_BASE 0xac00U
#define L_BASE 0x1100U
#define V_BASE 0x1161U
#define T_BASE 0x11a7U
#define L_COUNT 19U
#define V_COUNT 21U
#define T_COUNT 28U
#define N_COUNT (V_COUNT * T_COUNT)
#define S_COUNT (L_COUNT * N_COUNT)

static uint32_t props(uint32_t c) {
    if (c >= 32 && c < 127) {
        return 0;
    }
    if (c - S_BASE < S_COUNT) {
        return (c - S_BASE) % T_COUNT ? GB_LVT : GB_LV;
    }
    size_t lo = 0, hi = COUNT(properties);
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const struct triple *p = &properties[mid];
        if (c < p->a) {
            hi = mid;
        } else if (c > p->b) {
            lo = mid + 1;
        } else {
            return p->c;
        }
    }
    return 0;
}

int nonspacing_mark(uint32_t scalar) {
    return (props(scalar) & 128U) != 0;
}

static int control(unsigned kind) {
    return kind == GB_CR || kind == GB_LF || kind == GB_CONTROL;
}

/* UAX #29, extended grapheme clusters. Remember the three unbounded
 * left contexts as small state machines, independent of input length. */
int grapheme_step(struct grapheme *s, uint32_t scalar) {
    const unsigned p = props(scalar);
    const unsigned a = s->previous, b = p & 15U;
    const unsigned indic = (p >> 4) & 3U;
    const int pictograph = (p & 64U) != 0;
    int boundary = 1;
    if (s->started && a == GB_CR && b == GB_LF) {
        boundary = 0;
    } else if (s->started && !control(a) && !control(b)) {
        if ((a == GB_L && (b == GB_L || b == GB_V || b == GB_LV || b == GB_LVT)) ||
            ((a == GB_LV || a == GB_V) && (b == GB_V || b == GB_T)) ||
            ((a == GB_LVT || a == GB_T) && b == GB_T) ||
            b == GB_EXTEND || b == GB_ZWJ || b == GB_SPACINGMARK || a == GB_PREPEND ||
            (s->indic == 2 && indic == IC_CONSONANT) ||
            (s->pictograph == 2 && pictograph) ||
            (s->odd_flag && b == GB_REGIONAL_INDICATOR)) {
            boundary = 0;
        }
    }
    if (indic == IC_CONSONANT) {
        s->indic = 1;
    } else if (indic == IC_LINKER && s->indic) {
        s->indic = 2;
    } else if (indic != IC_EXTEND) {
        s->indic = 0;
    }
    if (pictograph) {
        s->pictograph = 1;
    } else if (s->pictograph == 1 && b == GB_ZWJ) {
        s->pictograph = 2;
    } else if (b != GB_EXTEND || s->pictograph != 1) {
        s->pictograph = 0;
    }
    s->odd_flag = b == GB_REGIONAL_INDICATOR && !s->odd_flag;
    s->previous = (uint8_t)b;
    s->started = 1;
    return boundary;
}

size_t grapheme_next(const uint32_t *text, size_t length) {
    struct grapheme s = {0};
    for (size_t i = 0; i < length; ++i) {
        if (grapheme_step(&s, text[i]) && i) {
            return i;
        }
    }
    return length;
}

size_t grapheme_previous(const uint32_t *text, size_t end) {
    struct grapheme s = {0};
    size_t last = 0;
    for (size_t i = 0; i < end; ++i) {
        if (grapheme_step(&s, text[i])) {
            last = i;
        }
    }
    return last;
}

/* Insertion or deletion may join the two clusters at the splice. */
size_t grapheme_ceil(const uint32_t *text, size_t length, size_t pos) {
    if (pos && pos < length) {
        struct grapheme s = {0};
        for (size_t i = 0; i < length; ++i) {
            if (grapheme_step(&s, text[i]) && i >= pos) {
                return i;
            }
        }
        return length;
    }
    return pos < length ? pos : length;
}

static uint32_t combine(uint32_t a, uint32_t b) {
    if (a - L_BASE < L_COUNT && b - V_BASE < V_COUNT) {
        return S_BASE + (a - L_BASE) * N_COUNT + (b - V_BASE) * T_COUNT;
    }
    if (a - S_BASE < S_COUNT && (a - S_BASE) % T_COUNT == 0 &&
        b > T_BASE && b - T_BASE < T_COUNT) {
        return a + b - T_BASE;
    }
    size_t lo = 0, hi = COUNT(compositions);
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const struct triple *p = &compositions[mid];
        if (a == p->a && b == p->b) {
            return p->c;
        }
        if (a < p->a || (a == p->a && b < p->b)) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return 0;
}

struct sequence {
    uint32_t *out;
    size_t length, capacity;
};

static int decompose(struct sequence *s, uint32_t c) {
    if (c - S_BASE < S_COUNT) {
        const uint32_t n = c - S_BASE;
        return decompose(s, L_BASE + n / N_COUNT) &&
            decompose(s, V_BASE + (n % N_COUNT) / T_COUNT) &&
            (!(n % T_COUNT) || decompose(s, T_BASE + n % T_COUNT));
    }
    size_t lo = 0, hi = COUNT(decompositions);
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const struct triple *p = &decompositions[mid];
        if (c == p->a) {
            return decompose(s, p->b) && (!p->c || decompose(s, p->c));
        }
        if (c < p->a) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    if (s->length == s->capacity) {
        return 0;
    }
    /* Stable canonical ordering within the current combining sequence. */
    size_t i = s->length++;
    const unsigned klass = props(c) >> 8;
    while (klass && i && (props(s->out[i - 1]) >> 8) > klass) {
        s->out[i] = s->out[i - 1];
        --i;
    }
    s->out[i] = c;
    return 1;
}

size_t unicode_nfc(const uint32_t *text, size_t length, uint32_t *out, size_t capacity) {
    if (!length) {
        return 0;
    }
    if (!text || !out || text == out) {
        return SIZE_MAX;
    }
    struct sequence s = {out, 0, capacity};
    for (size_t i = 0; i < length; ++i) {
        const uint32_t c = text[i];
        if (c > 0x10ffffU || (c >= 0xd800U && c <= 0xdfffU) || !decompose(&s, c)) {
            return SIZE_MAX;
        }
    }
    size_t start = 0, used = 1;
    unsigned last = 0;
    for (size_t i = 1; i < s.length; ++i) {
        const unsigned klass = props(out[i]) >> 8;
        const uint32_t composed = (!last || last < klass) ? combine(out[start], out[i]) : 0;
        if (composed) {
            out[start] = composed;
        } else {
            if (!klass) {
                start = used;
            }
            out[used++] = out[i];
            last = klass;
        }
    }
    return used;
}
