#include <bidi.h>

/* UAX #9 through L2. Keep original classes, explicit levels, and resolved
 * levels separate: X10 and L1 must not read back implicit changes. */
struct class_range { uint32_t first, last; uint8_t kind; };
struct mirror { uint32_t c, other; uint8_t side; };
#include "../../third_party/text/direction.h"

#define COUNT(a) (sizeof(a) / sizeof(*(a)))
#define NONE BIDI_REMOVED
#define MAX_DEPTH 125U

struct paragraph {
    const uint32_t *text;
    uint8_t source[BIDI_CAP], type[BIDI_CAP], level[BIDI_CAP], pair[BIDI_CAP];
    uint8_t base;
};

static uint8_t kind(uint32_t c) {
    size_t lo = 0, hi = COUNT(classes);
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const struct class_range *entry = classes + mid;
        if (c < entry->first) {
            hi = mid;
        } else if (c > entry->last) {
            lo = mid + 1;
        } else {
            return entry->kind;
        }
    }
    return BD_L;
}

static const struct mirror *mirror(uint32_t c) {
    size_t lo = 0, hi = COUNT(mirrors);
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (mirrors[mid].c == c) {
            return mirrors + mid;
        }
        if (mirrors[mid].c < c) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return 0;
}

uint32_t bidi_mirror(uint32_t c) {
    const struct mirror *m = mirror(c);
    return m ? m->other : c;
}

int bidi_control(uint32_t c) {
    return c == 0x61c || c == 0x200e || c == 0x200f ||
        (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069);
}

uint32_t bidi_anchor(uint32_t c) {
    const uint8_t t = kind(c);
    return bidi_control(c) || t == BD_BN || t == BD_B || t == BD_S ? 0xfffdU : c;
}

static int isolate(uint8_t t) {
    return t == BD_LRI || t == BD_RLI || t == BD_FSI;
}

static uint8_t direction(uint8_t level) {
    return (level & 1U) ? BD_R : BD_L;
}

/* P2/P3 and X5c skip nested isolates even if explicit depth overflows. */
static uint8_t first_strong(const struct paragraph *p, size_t i, size_t end) {
    for (; i < end; ++i) {
        const uint8_t t = p->source[i];
        if (t == BD_L || t == BD_R || t == BD_AL) {
            return t == BD_L ? BD_L : BD_R;
        }
        if (isolate(t)) {
            i = p->pair[i];
        }
    }
    return BD_L;
}

static void explicit_levels(struct paragraph *p, size_t n) {
    struct status { uint8_t level, override, isolated; };
    struct status stack[MAX_DEPTH + 1U] = {{p->base, NONE, 0}};
    size_t top = 0, embeddings = 0, overflow = 0, isolates = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t t = p->source[i];
        struct status current = stack[top];
        p->type[i] = t;
        p->level[i] = NONE;
        if (t == BD_BN) {
            continue;
        }
        if (t == BD_B) {
            p->level[i] = p->base;
            continue;
        }
        if (t == BD_PDF) {
            if (!overflow) {
                if (embeddings) {
                    --embeddings;
                } else if (top && !current.isolated) {
                    --top;
                }
            }
            continue;
        }
        if (t == BD_PDI) {
            if (overflow) {
                --overflow;
            } else if (isolates) {
                embeddings = 0;
                while (!stack[top].isolated) {
                    --top;
                }
                --isolates;
                current = stack[--top];
            }
        }
        const uint8_t opening = (uint8_t)isolate(t);
        const int embedding = t == BD_LRE || t == BD_RLE || t == BD_LRO || t == BD_RLO;
        if (!embedding) {
            p->level[i] = current.level;
            if (current.override != NONE) {
                p->type[i] = current.override;
            }
        }
        if (embedding || opening) {
            const int right = t == BD_RLE || t == BD_RLO || t == BD_RLI ||
                (t == BD_FSI && first_strong(p, i + 1, p->pair[i] == NONE ? n : p->pair[i]) == BD_R);
            const unsigned level = current.level + 1U + ((current.level & 1U) == (unsigned)right);
            if (level <= MAX_DEPTH && !overflow && !embeddings) {
                const uint8_t force = t == BD_RLO ? BD_R : t == BD_LRO ? BD_L : NONE;
                stack[++top] = (struct status){(uint8_t)level, force, opening};
                isolates += opening;
            } else if (opening) {
                ++overflow;
            } else if (!overflow) {
                ++embeddings;
            }
        }
    }
}

static int number(uint8_t t) {
    return t == BD_EN || t == BD_AN;
}

static void weak(uint8_t *t, size_t n, uint8_t sos) {
    /* W1 */
    uint8_t prev = sos;
    for (size_t i = 0; i < n; ++i) {
        if (t[i] == BD_NSM) {
            t[i] = prev;
        }
        prev = isolate(t[i]) || t[i] == BD_PDI ? BD_ON : t[i];
    }
    /* W2 and W3. Remember AL before converting it. */
    uint8_t strong = sos;
    for (size_t i = 0; i < n; ++i) {
        if (t[i] == BD_L || t[i] == BD_R || t[i] == BD_AL) {
            strong = t[i];
            if (strong == BD_AL) {
                t[i] = BD_R;
            }
        } else if (strong == BD_AL && t[i] == BD_EN) {
            t[i] = BD_AN;
        }
    }
    /* W4 */
    for (size_t i = 1; i + 1 < n; ++i) {
        const uint8_t left = t[i - 1];
        if (left == t[i + 1] && ((t[i] == BD_CS && number(left)) ||
                (t[i] == BD_ES && left == BD_EN))) {
            t[i] = left;
        }
    }
    /* W5 */
    for (size_t i = 0; i < n;) {
        if (t[i] != BD_ET) {
            ++i;
            continue;
        }
        size_t start = i;
        while (i < n && t[i] == BD_ET) {
            ++i;
        }
        if ((start && t[start - 1] == BD_EN) || (i < n && t[i] == BD_EN)) {
            while (start < i) {
                t[start++] = BD_EN;
            }
        }
    }
    /* W6 and W7 */
    strong = sos;
    for (size_t i = 0; i < n; ++i) {
        if (t[i] == BD_ES || t[i] == BD_ET || t[i] == BD_CS) {
            t[i] = BD_ON;
        } else if (t[i] == BD_L || t[i] == BD_R) {
            strong = t[i];
        } else if (strong == BD_L && t[i] == BD_EN) {
            t[i] = BD_L;
        }
    }
}

static uint8_t strong_type(uint8_t t) {
    return number(t) ? BD_R : t == BD_L || t == BD_R ? t : NONE;
}

static uint32_t canonical(uint32_t c) {
    return c == 0x232a ? 0x3009 : c;
}

static void brackets(const struct paragraph *p, const uint8_t *seq, uint8_t *t, size_t n,
        uint8_t sos, uint8_t dir) {
    /* BD16. Record matches before changing any types. Overflow discards
     * all matches in this isolating run sequence. */
    struct opening { uint32_t close; uint8_t at; } stack[63];
    size_t depth = 0;
    uint8_t paired[BIDI_CAP] = {0};
    for (size_t i = 0; i < n; ++i) {
        if (t[i] != BD_ON) {
            continue;
        }
        const struct mirror *m = mirror(p->text[seq[i]]);
        if (m && m->side == 1) {
            if (depth == COUNT(stack)) {
                return;
            }
            stack[depth++] = (struct opening){canonical(m->other), (uint8_t)i};
        } else if (m && m->side == 2) {
            for (size_t j = depth; j > 0; --j) {
                if (stack[j - 1].close == canonical(m->c)) {
                    paired[stack[j - 1].at] = (uint8_t)i;
                    depth = j - 1;
                    break;
                }
            }
        }
    }
    /* N0: visit in opening order, including already resolved outer brackets
     * when determining the preceding strong type for a nested pair. */
    uint8_t before = sos;
    for (size_t i = 0; i < n; ++i) {
        if (paired[i]) {
            uint8_t resolved = NONE;
            for (size_t j = i + 1; j < paired[i]; ++j) {
                const uint8_t s = strong_type(t[j]);
                if (s == dir) {
                    resolved = dir;
                    break;
                }
                if (s != NONE) {
                    resolved = before;
                }
            }
            if (resolved != NONE) {
                for (unsigned side = 0; side < 2; ++side) {
                    size_t pos = side ? paired[i] : i;
                    t[pos++] = resolved;
                    while (pos < n && p->source[seq[pos]] == BD_NSM) {
                        t[pos++] = resolved;
                    }
                }
            }
        }
        if (strong_type(t[i]) != NONE) {
            before = strong_type(t[i]);
        }
    }
}

static void resolve_sequence(const struct paragraph *p, struct bidi_line *out,
        const uint8_t *seq, size_t n, uint8_t sos, uint8_t eos) {
    uint8_t t[BIDI_CAP];
    const uint8_t level = p->level[seq[0]], dir = direction(level);
    for (size_t i = 0; i < n; ++i) {
        t[i] = p->type[seq[i]];
    }
    weak(t, n, sos);
    brackets(p, seq, t, n, sos, dir);
    /* N1 and N2 */
    uint8_t left = sos;
    for (size_t i = 0; i < n;) {
        if (strong_type(t[i]) != NONE) {
            left = strong_type(t[i++]);
        } else {
            size_t start = i++;
            while (i < n && strong_type(t[i]) == NONE) {
                ++i;
            }
            const uint8_t right = i < n ? strong_type(t[i]) : eos;
            while (start < i) {
                t[start++] = left == right ? left : dir;
            }
        }
    }
    /* I1 and I2 */
    for (size_t i = 0; i < n; ++i) {
        unsigned increment = dir == BD_R ? (unsigned)(t[i] != BD_R) :
            t[i] == BD_R ? 1U : number(t[i]) ? 2U : 0U;
        out->level[seq[i]] = (uint8_t)(level + increment);
    }
}

static uint8_t boundary(uint8_t a, uint8_t b) {
    return direction(a > b ? a : b);
}

static void implicit_levels(const struct paragraph *p, struct bidi_line *out) {
    /* X10: walk maximal level runs in logical order. A run ending with a
     * matched isolate can continue at its PDI across the isolated content. */
    const uint8_t *logical = out->order;
    size_t n = out->count;
    uint8_t index[BIDI_CAP], seen[BIDI_CAP] = {0};
    for (size_t i = 0; i < n; ++i) {
        index[logical[i]] = (uint8_t)i;
    }
    for (size_t i = 0; i < n; ++i) {
        if (seen[i]) {
            continue;
        }
        uint8_t seq[BIDI_CAP];
        const uint8_t level = p->level[logical[i]];
        const uint8_t sos = boundary(level, i ? p->level[logical[i - 1]] : p->base);
        size_t j = i, count = 0;
        for (;;) {
            do {
                seen[j] = 1;
                seq[count++] = logical[j++];
            } while (j < n && p->level[logical[j]] == level);
            const uint8_t last = seq[count - 1];
            if (!isolate(p->source[last]) || p->pair[last] == NONE) {
                break;
            }
            j = index[p->pair[last]];
        }
        const int at_end = j == n || isolate(p->source[seq[count - 1]]);
        const uint8_t eos = boundary(level, at_end ? p->base : p->level[logical[j]]);
        resolve_sequence(p, out, seq, count, sos, eos);
    }
}

static void reorder(const struct paragraph *p, struct bidi_line *out) {
    /* L1 */
    int trailing = 1;
    unsigned highest = 0;
    for (size_t i = out->count; i; --i) {
        const uint8_t at = out->order[i - 1], t = p->source[at];
        if (t == BD_S || t == BD_B) {
            trailing = 1;
        } else if (t != BD_WS && t != BD_PDI && !isolate(t)) {
            trailing = 0;
        }
        if (trailing) {
            out->level[at] = p->base;
        }
        if (out->level[at] > highest) {
            highest = out->level[at];
        }
    }
    /* L2 */
    for (unsigned level = highest; level > 0; --level) {
        for (size_t i = 0; i < out->count;) {
            if (out->level[out->order[i]] < level) {
                ++i;
                continue;
            }
            size_t left = i;
            while (i < out->count && out->level[out->order[i]] >= level) {
                ++i;
            }
            size_t right = i - 1;
            while (left < right) {
                const uint8_t saved = out->order[left];
                out->order[left++] = out->order[right];
                out->order[right--] = saved;
            }
        }
    }
}

int bidi_resolve(const uint32_t *text, size_t n, enum paragraph_direction hint,
        struct bidi_line *out) {
    if (!out || n > BIDI_CAP || (n && !text) || (unsigned)hint > BIDI_AUTO) {
        return 0;
    }
    struct paragraph p;
    p.text = text;
    uint8_t openings[BIDI_CAP];
    size_t depth = 0;
    for (size_t i = 0; i < n; ++i) {
        if (text[i] > 0x10ffffU || (text[i] >= 0xd800 && text[i] <= 0xdfff)) {
            return 0;
        }
        p.source[i] = kind(text[i]);
        p.pair[i] = NONE;
        if (p.source[i] == BD_B && i + 1 < n) {
            return 0;
        }
        if (isolate(p.source[i])) {
            openings[depth++] = (uint8_t)i;
        } else if (p.source[i] == BD_PDI && depth) {
            p.pair[openings[--depth]] = (uint8_t)i;
        }
    }
    p.base = hint == BIDI_AUTO ? (uint8_t)(first_strong(&p, 0, n) == BD_R) : (uint8_t)hint;
    explicit_levels(&p, n);
    out->base = p.base;
    out->count = 0;
    for (size_t i = 0; i < n; ++i) {
        out->level[i] = p.level[i];
        if (p.level[i] != NONE) {
            out->order[out->count++] = (uint8_t)i;
        }
    }
    implicit_levels(&p, out);
    reorder(&p, out);
    return 1;
}
