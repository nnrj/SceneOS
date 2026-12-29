#include "joining.h"

struct joining_range { uint32_t first, last; uint8_t flags; };
struct arabic_forms { uint16_t base, glyph[4]; };
#include "../../third_party/text/joining.h"

#define COUNT(a) (sizeof(a) / sizeof(*(a)))
#define TRANSPARENT 4U

static uint8_t joining(uint32_t c) {
    size_t lo = 0, hi = COUNT(joining_types);
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const struct joining_range *p = joining_types + mid;
        if (c < p->first) {
            hi = mid;
        } else if (c > p->last) {
            lo = mid + 1;
        } else {
            return p->flags;
        }
    }
    return 0;
}

static const struct arabic_forms *lookup(uint32_t c) {
    size_t lo = 0, hi = COUNT(forms);
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (c == forms[mid].base) {
            return forms + mid;
        }
        if (c < forms[mid].base) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return 0;
}

static uint32_t lam_alef(uint32_t alef) {
    switch (alef) {
        case 0x622: return 0xfef5;
        case 0x623: return 0xfef7;
        case 0x625: return 0xfef9;
        case 0x627: return 0xfefb;
        default: return 0;
    }
}

/* Transparent marks do not interrupt joining. A ZWNJ in the preceding
 * grapheme breaks the connection. ZWJ can force a form at either edge. */
void contextual_forms(struct text_run *run) {
    uint8_t left[RUN_CAP] = {0}, right[RUN_CAP] = {0}, force[RUN_CAP] = {0};
    const struct arabic_forms *available[RUN_CAP] = {0};
    for (unsigned i = 0; i < run->count; ++i) {
        struct run_item *item = &run->items[i];
        if (!(item->level & 1U) || item->cells != 1) {
            continue;
        }
        uint32_t normalized[4U * CLUSTER_LIMIT];
        const size_t n = unicode_nfc(item->text, item->length, normalized, COUNT(normalized));
        if (!n || n > CLUSTER_LIMIT) {
            continue;
        }
        int supported = 1;
        for (size_t j = 1; j < n; ++j) {
            const uint32_t mark = normalized[j];
            if (mark != 0x200c && mark != 0x200d &&
                    (!nonspacing_mark(mark) || cell_width(mark) != 1)) {
                supported = 0;
            }
        }
        if (!supported) {
            continue;
        }
        const uint32_t c = normalized[0];
        const struct arabic_forms *entry = lookup(c);
        if (!entry && c != 0x640 && c != 0x200d) {
            continue;
        }
        const uint8_t flags = joining(c);
        item->shaped = c != 0x200d;
        available[i] = entry;
        right[i] = flags & 1U;
        left[i] = flags & 2U;
        for (size_t j = 1; j < n; ++j) {
            if (joining(normalized[j]) == TRANSPARENT) {
                continue;
            }
            if (normalized[j] == 0x200d) {
                force[i] = left[i];
            } else {
                left[i] = 0;
            }
        }
        item->length = (unsigned)n;
        memcpy(item->text, normalized, n * sizeof(*normalized));
    }
    for (unsigned i = 0; i < run->count; ++i) {
        struct run_item *item = &run->items[i];
        if (i && right[i] && left[i - 1] && item->level == run->items[i - 1].level) {
            run->items[i - 1].joins |= 2;
            item->joins |= 1;
        }
        item->joins |= force[i];
    }
    for (unsigned i = 0; i < run->count; ++i) {
        struct run_item *item = &run->items[i];
        if (!available[i]) {
            continue;
        }
        if (item->text[0] == 0x644 && (item->joins & 2U) && !force[i] && i + 1 < run->count &&
                (run->items[i + 1].joins & 1U)) {
            const uint32_t ligature = lam_alef(run->items[i + 1].text[0]);
            if (ligature) {
                /* The alef is visually leftmost. Draw both cells from that
                 * position, retaining the lam's logical slot and marks. */
                struct run_item *alef = &run->items[++i];
                alef->text[0] = ligature + (item->joins & 1U);
                alef->shaped = 2;
                alef->joins = item->joins & 1U;
                item->text[0] = 0;
                item->joins = 0;
                continue;
            }
        }
        const uint32_t glyph = available[i]->glyph[item->joins];
        if (glyph) {
            item->text[0] = glyph;
        }
    }
}
