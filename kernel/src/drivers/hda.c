#include "hda.h"

#include <scene/arch.h>
#include <scene/clock.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/physical.h>

/* Intel High Definition Audio 1.0a, sections 3, 4 and 7. One direct
 * analog output route. No input stream or microphone verbs. */
#define REG16(p, off) (*(volatile uint16_t *)((p) + (off)))
#define REG32(p, off) (*(volatile uint32_t *)((p) + (off)))
#define GCTL 0x08
#define STATESTS 0x0e
#define INTCTL 0x20
#define ICOI 0x60
#define ICII 0x64
#define ICIS 0x68
#define PCM_FORMAT 0x11U /* 48 kHz, signed 16 bit, stereo */
#define TIMEOUT UINT64_C(50000000)
#define COMPLETE 4U
#define ERRORS 24U
#define TAG 1U
#define PERIOD_BYTES (HDA_FRAMES * sizeof(struct scene_pcm))

struct entry {
    uint64_t address;
    uint32_t length, interrupt;
};
_Static_assert(sizeof(struct entry) == 16 && PERIOD_BYTES == SCENE_PAGE_SIZE, "HDA DMA format");

static bool wait_bits(volatile uint8_t *address, uint8_t mask, uint8_t desired) {
    const uint64_t start = scene_clock_monotonic_ns();
    while ((*address & mask) != desired) {
        if (scene_clock_monotonic_ns() - start >= TIMEOUT) {
            return false;
        }
        scene_arch_cpu_relax();
    }
    return true;
}

static void delay(uint64_t ns) {
    const uint64_t start = scene_clock_monotonic_ns();
    while (scene_clock_monotonic_ns() - start < ns) {
        scene_arch_cpu_relax();
    }
}

static bool reset(struct hda *h) {
    volatile uint8_t *r = h->regs;
    REG32(r, INTCTL) = 0;
    r[0x4c] = 0; /* CORB */
    r[0x5c] = 0; /* RIRB */
    if (!wait_bits(r + 0x4c, 2, 0) || !wait_bits(r + 0x5c, 2, 0)) {
        return false;
    }
    REG32(r, GCTL) = 0;
    if (!wait_bits(r + GCTL, 1, 0)) {
        return false;
    }
    delay(100000);
    REG32(r, GCTL) = 1;
    if (!wait_bits(r + GCTL, 1, 1)) {
        return false;
    }
    delay(1000000);
    return true;
}

/* Immediate verbs are serialized during probing with both DMA rings off. */
static bool verb(struct hda *h, unsigned node, uint32_t request, uint32_t *answer) {
    volatile uint8_t *r = h->regs;
    if (node >= 128 || !wait_bits(r + ICIS, 1, 0)) {
        return false;
    }
    REG16(r, ICIS) = 2;
    REG32(r, ICOI) = (h->codec << 28) | (node << 20) | request;
    REG16(r, ICIS) = 1;
    if (!wait_bits(r + ICIS, 3, 2)) {
        return false;
    }
    const uint16_t status = REG16(r, ICIS);
    const uint32_t result = REG32(r, ICII);
    REG16(r, ICIS) = 2;
    if ((status & 8U) && ((status & 4U) || ((status >> 4) & 15U) != h->codec)) {
        return false;
    }
    if (answer) {
        *answer = result;
    }
    return true;
}

static bool param(struct hda *h, unsigned node, unsigned id, uint32_t *result) {
    return verb(h, node, 0xf0000U | id, result);
}

static bool children(struct hda *h, unsigned node, unsigned *first, unsigned *end) {
    uint32_t range;
    if (!param(h, node, 4, &range)) {
        return false;
    }
    *first = (range >> 16) & 255U;
    *end = *first + (range & 255U);
    return *first > node && *end <= 128;
}

static bool unmute(struct hda *h, unsigned group, unsigned node, uint32_t caps) {
    if (!(caps & 4U)) {
        return true;
    }
    uint32_t amp;
    if (!param(h, (caps & 8U) ? node : group, 0x12, &amp)) {
        return false;
    }
    const unsigned gain = amp & 127U;
    return !amp || (gain <= ((amp >> 8) & 127U) && verb(h, node, 0x3b000U | gain, 0));
}

static bool route(struct hda *h, unsigned group, unsigned first, unsigned end, unsigned pin) {
    uint32_t p, caps, count, connection;
    if (!param(h, pin, 9, &p) || ((p >> 20) & 15U) != 4 || !(p & 256U) || (p & 512U) ||
        !param(h, pin, 12, &caps) || !(caps & 16U) ||
        !param(h, pin, 14, &count) || count != 1 || !verb(h, pin, 0xf0200, &connection)) {
        return false;
    }
    const unsigned dac = connection & 255U;
    uint32_t w, pcm, formats;
    if (dac < first || dac >= end || !param(h, dac, 9, &w) || ((w >> 20) & 15U) ||
        (w & 512U) || !(w & 1U)) {
        return false;
    }
    const unsigned format_node = (w & 16U) ? dac : group;
    if (!param(h, format_node, 10, &pcm) || (pcm & 0x20040U) != 0x20040U ||
        !param(h, format_node, 11, &formats) || !(formats & 1U)) {
        return false;
    }
    uint32_t result;
    if (!verb(h, dac, 0x20000U | PCM_FORMAT, 0) || !verb(h, dac, 0xa0000, &result) ||
        result != PCM_FORMAT || !verb(h, dac, 0x70600U | (TAG << 4), 0) ||
        !verb(h, dac, 0xf0600, &result) || result != (TAG << 4) ||
        !unmute(h, group, dac, w) || !unmute(h, group, pin, p) ||
        !verb(h, pin, 0x70740, 0) || !verb(h, pin, 0xf0700, &result) || !(result & 0x40U)) {
        return false;
    }
    h->converter = dac;
    h->pin = pin;
    return true;
}

static bool discover(struct hda *h) {
    const uint16_t present = REG16(h->regs, STATESTS);
    REG16(h->regs, STATESTS) = present;
    for (unsigned codec = 0; codec < 15; ++codec) {
        if (!(present & (1U << codec))) {
            continue;
        }
        h->codec = codec;
        unsigned first, end;
        uint32_t id;
        if (!param(h, 0, 0, &id) || !id || id == UINT32_MAX || !children(h, 0, &first, &end)) {
            continue;
        }
        for (unsigned group = first; group < end; ++group) {
            uint32_t type;
            unsigned low, high;
            if (!param(h, group, 5, &type) || (type & 255U) != 1 ||
                !children(h, group, &low, &high)) {
                continue;
            }
            for (unsigned pin = low; pin < high; ++pin) {
                if (route(h, group, low, high, pin)) {
                    scene_log_hex("HDA codec: ", id);
                    scene_log_u64("HDA output converter: ", h->converter);
                    scene_log_u64("HDA output pin: ", pin);
                    return true;
                }
            }
        }
    }
    return false;
}

static void interrupt(void *context) {
    struct hda *h = context;
    const uint8_t status = h->stream[3] & (COMPLETE | ERRORS);
    if (status) {
        h->stream[3] = status;
        __atomic_fetch_or(&h->error, status & ERRORS, __ATOMIC_RELAXED);
        __atomic_fetch_add(&h->interrupts, 1, __ATOMIC_RELAXED);
        (void)scene_wait_queue_wake_one(&h->changed);
    }
}

bool hda_position(struct hda *h, uint32_t *position) {
    const uint8_t status = h->stream[3];
    if (!h->msi && (status & COMPLETE)) {
        h->stream[3] = COMPLETE;
    }
    const uint32_t bytes = REG32(h->stream, 4);
    if ((status & ERRORS) || __atomic_load_n(&h->error, __ATOMIC_RELAXED) ||
        bytes >= HDA_PERIODS * PERIOD_BYTES) {
        return false;
    }
    *position = bytes / sizeof(struct scene_pcm);
    return true;
}

bool hda_stop(struct hda *h) {
    REG32(h->regs, INTCTL) = 0;
    REG16(h->stream, 0) = 0;
    if (!wait_bits(h->stream, 2, 0)) {
        return false;
    }
    h->stream[3] = COMPLETE | ERRORS;
    return true;
}

bool hda_start(struct hda *h) {
    volatile uint8_t *s = h->stream;
    if (!hda_stop(h)) {
        return false;
    }
    REG16(s, 0) = 1;
    if (!wait_bits(s, 1, 1)) {
        return false;
    }
    REG16(s, 0) = 0;
    if (!wait_bits(s, 1, 0)) {
        return false;
    }
    __atomic_store_n(&h->error, 0, __ATOMIC_RELAXED);
    s[2] = TAG << 4;
    REG32(s, 8) = HDA_PERIODS * PERIOD_BYTES;
    REG16(s, 12) = HDA_PERIODS - 1;
    REG16(s, 18) = PCM_FORMAT;
    REG32(s, 24) = (uint32_t)h->dma.bus;
    REG32(s, 28) = (uint32_t)(h->dma.bus >> 32);
    s[3] = COMPLETE | ERRORS;
    if (h->msi) {
        REG32(h->regs, INTCTL) = (1U << 31) | (1U << h->index);
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    REG16(s, 0) = h->msi ? 30 : 2;
    return wait_bits(s, 2, 2);
}

bool hda_close(struct hda *h) {
    if (!h->owner) {
        return true;
    }
    const bool stopped = (!h->stream || hda_stop(h)) && (!h->regs || reset(h));
    if ((h->master && !scene_pci_master(h->owner, false)) || !stopped ||
        (h->msi && !scene_pci_msi_detach(h->owner)) ||
        (h->dma.cpu && !scene_pci_dma_free(h->owner, &h->dma)) || !scene_pci_release(h->owner)) {
        return false;
    }
    *h = (struct hda){0};
    return true;
}

bool hda_open(struct hda *h) {
    const struct scene_pci_function *pci = scene_pci_find(4, 3, 0, 0);
    if (h->owner || !pci || !(h->owner = scene_pci_claim(pci))) {
        return false;
    }
    h->regs = scene_pci_region(h->owner, 0, 0, 4096);
    if (!h->regs || !reset(h)) {
        return false;
    }
    const uint16_t caps = REG16(h->regs, 0);
    h->index = (caps >> 8) & 15U;
    if (!(caps >> 12) || !discover(h) ||
        !scene_pci_dma_allocate(h->owner, HDA_PERIODS + 1, 1, &h->dma) ||
        (!(caps & 1U) && ((h->dma.bus + h->dma.size - 1) >> 32))) {
        return false;
    }
    h->stream = h->regs + 0x80U + h->index * 32U;
    struct entry *list = h->dma.cpu;
    h->samples = (struct scene_pcm *)((uint8_t *)h->dma.cpu + SCENE_PAGE_SIZE);
    for (unsigned i = 0; i < HDA_PERIODS; ++i) {
        list[i] = (struct entry){h->dma.bus + (i + 1U) * SCENE_PAGE_SIZE, PERIOD_BYTES, 1};
    }
    h->msi = scene_pci_msi_attach(h->owner, interrupt, h);
    h->master = scene_pci_master(h->owner, true);
    return h->master;
}
