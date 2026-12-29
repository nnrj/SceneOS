#include <scene/ahci.h>
#include <scene/clock.h>
#include <scene/cpu.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/pci_driver.h>
#include <scene/physical.h>
#include <scene/thread.h>

#include "../core/thread_internal.h"

/* AHCI 1.3.1 sections 3, 4, 6, 10. The queue serializes whole requests.
 * One non-NCQ command in slot 0, one driver-private PRD. Never map the
 * caller's stack or a file page for DMA. */
enum {
    CAP = 0, GHC = 1, IS = 2, PI = 3, VS = 4, CAP2 = 9,
    PORT = 0x100 / 4, STRIDE = 0x80 / 4,
    CLB = 0, FB = 2, PIS = 4, IE = 5, CMD = 6, TFD = 8, SIG = 9,
    SSTS = 10, SERR = 12, SACT = 13, CI = 14,
    START = 1, RECEIVE = 16, RECEIVING = 1 << 14, RUNNING = 1 << 15,
    BUSY = 128, DRQ = 8, DEVICE_FAULT = 32, ERROR = 1,
    READ_EXT = 0x25, WRITE_EXT = 0x35, FLUSH_EXT = 0xea, IDENTIFY = 0xec
};

#define AHCI_ENABLE (1U << 31)
#define IRQ_ENABLE 2U
#define HOST_RESET 1U
#define FAILED UINT32_C(0x7d800000) /* TFES, HBFS, HBDS, IFS, INFS, IPMS, OFS */
#define LINK_CHANGE ((1U << 22) | (1U << 6))
#define NOTIFY (FAILED | LINK_CHANGE | 3U)
#define ENGINE_NS UINT64_C(500000000)
#define RESET_NS UINT64_C(1000000000)
#define IO_NS UINT64_C(2000000000)

struct header {
    uint16_t flags, entries;
    volatile uint32_t transferred;
    uint64_t table;
    uint32_t reserved[4];
};

struct descriptor {
    uint64_t address;
    uint32_t reserved, last_byte;
};

struct page {
    struct header list[32];
    uint8_t received[256];
    uint8_t fis[64], packet[16], reserved[48];
    struct descriptor prd;
    uint16_t payload[SCENE_BLOCK_SIZE / 2];
};

_Static_assert(sizeof(struct header) == 32 && sizeof(struct descriptor) == 16, "AHCI command layout");
_Static_assert(offsetof(struct page, received) == 1024 && offsetof(struct page, fis) == 1280 &&
    offsetof(struct page, prd) == 1408 && sizeof(struct page) <= SCENE_PAGE_SIZE, "AHCI DMA layout");

struct controller {
    scene_pci_handle owner;
    volatile uint32_t *host, *port;
    struct scene_dma_buffer dma;
    struct scene_wait_queue wake;
    struct scene_block_device *bound;
    uint32_t ports, events;
    uint64_t interrupts, sectors;
    uint8_t serial[20];
    bool msi, master, online;
};

static struct controller disk;

static bool wait_bits(volatile uint32_t *reg, uint32_t mask, uint32_t value, uint64_t limit) {
    const uint64_t start = scene_clock_monotonic_ns();
    while ((*reg & mask) != value) {
        const uint64_t now = scene_clock_monotonic_ns();
        if (now - start >= limit) {
            return false;
        }
        if (now - start > UINT64_C(200000) && scene_thread_can_wait()) {
            (void)scene_thread_sleep_until(now + UINT64_C(1000000));
        } else {
            scene_arch_cpu_relax();
        }
    }
    return true;
}

/* No device selection by order. Q35's onboard adapter (00:1f.2) belongs to
 * firmware and boot media. Only the separately assigned 00:06.0 is eligible. */
static const struct scene_pci_function *adapter(void) {
    for (size_t index = 0; ; ++index) {
        const struct scene_pci_function *f = scene_pci_find(1, 6, 1, index);
        if (!f) {
            return 0;
        }
        const struct scene_pci_address a = f->address;
        if (!a.segment && !a.bus && a.slot == 6 && !a.function &&
            f->vendor == 0x8086 && f->device == 0x2922) {
            return f;
        }
    }
}

static bool eligible(struct controller *d, uint64_t bytes) {
    volatile uint32_t *h = d->host;
    d->ports = h[PI];
    const unsigned ports = (h[CAP] & 31U) + 1U;
    if ((h[VS] >> 16) != 1 || (h[CAP2] & 1U) || !(d->ports & 1U) ||
        (ports < 32 && d->ports >> ports) ||
        bytes < (PORT + ports * STRIDE) * sizeof(uint32_t)) {
        return false;
    }
    for (unsigned i = 0; i < ports; ++i) {
        if (!(d->ports & (1U << i))) {
            continue;
        }
        volatile uint32_t *p = h + PORT + i * STRIDE;
        if (p[CI] || p[SACT] || (p[SSTS] & 15U) != (i ? 0U : 3U)) {
            return false;
        }
    }
    d->port = h + PORT;
    return true;
}

static bool stop_engines(struct controller *d) {
    d->online = false;
    d->host[GHC] = AHCI_ENABLE;
    for (unsigned i = 0; i < 32; ++i) {
        if (!(d->ports & (1U << i))) {
            continue;
        }
        volatile uint32_t *p = d->host + PORT + i * STRIDE;
        p[IE] = 0;
        p[CMD] &= ~(uint32_t)START;
        if (!wait_bits(p + CMD, RUNNING | START, 0, ENGINE_NS)) {
            return false;
        }
        p[CMD] &= ~(uint32_t)RECEIVE;
        if (!wait_bits(p + CMD, RECEIVING | RECEIVE, 0, ENGINE_NS)) {
            return false;
        }
    }
    return true;
}

static bool reset(struct controller *d) {
    if (!stop_engines(d)) {
        return false;
    }
    d->host[GHC] = AHCI_ENABLE | HOST_RESET;
    if (!wait_bits(d->host + GHC, HOST_RESET, 0, RESET_NS)) {
        return false;
    }
    d->host[GHC] = AHCI_ENABLE;
    return (d->host[GHC] & (AHCI_ENABLE | IRQ_ENABLE | HOST_RESET)) == AHCI_ENABLE &&
        d->host[PI] == d->ports && !d->port[CI] && !d->port[SACT] &&
        !(d->port[CMD] & (START | RECEIVE | RUNNING | RECEIVING));
}

static uint32_t acknowledge(struct controller *d) {
    const uint32_t status = d->port[PIS];
    if (status) {
        d->port[PIS] = status;
    }
    d->host[IS] = 1;
    return status;
}

static void interrupt(void *context) {
    struct controller *d = context;
    if (d->host[IS] & 1U) {
        __atomic_fetch_or(&d->events, acknowledge(d), __ATOMIC_RELEASE);
        __atomic_fetch_add(&d->interrupts, 1, __ATOMIC_RELAXED);
        (void)scene_wait_queue_wake_one(&d->wake);
    }
}

static bool launch(struct controller *d) {
    volatile uint32_t *p = d->port;
    const uint64_t list = d->dma.bus;
    const uint64_t receive = list + offsetof(struct page, received);
    memset(d->dma.cpu, 0, d->dma.size);
    p[CLB] = (uint32_t)list;
    p[CLB + 1] = (uint32_t)(list >> 32);
    p[FB] = (uint32_t)receive;
    p[FB + 1] = (uint32_t)(receive >> 32);
    if (p[CLB] != (uint32_t)list || p[CLB + 1] != list >> 32 ||
        p[FB] != (uint32_t)receive || p[FB + 1] != receive >> 32) {
        return false;
    }
    if (!d->master) {
        d->master = scene_pci_master(d->owner, true);
        if (!d->master) {
            return false;
        }
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    p[CMD] |= RECEIVE | 6U;
    if (!wait_bits(p + CMD, RECEIVING, RECEIVING, ENGINE_NS) ||
        !wait_bits(p + SSTS, 0xf0f, 0x103, RESET_NS) ||
        !wait_bits(p + TFD, BUSY | DRQ, 0, RESET_NS) || p[SIG] != 0x101U) {
        return false;
    }
    p[SERR] = p[SERR];
    (void)acknowledge(d);
    __atomic_store_n(&d->events, 0, __ATOMIC_RELEASE);
    p[CMD] |= START;
    if (!wait_bits(p + CMD, RUNNING, RUNNING, ENGINE_NS)) {
        return false;
    }
    if (d->msi) {
        p[IE] = NOTIFY;
        d->host[GHC] = AHCI_ENABLE | IRQ_ENABLE;
    }
    return true;
}

static bool complete(void *context) {
    struct controller *d = context;
    return !(d->port[CI] & 1U) || ((d->port[PIS] |
        __atomic_load_n(&d->events, __ATOMIC_ACQUIRE)) & (FAILED | LINK_CHANGE));
}

static enum scene_block_result issue(struct controller *d, uint8_t op, uint64_t lba,
        const uint8_t *in) {
    volatile uint32_t *p = d->port;
    struct page *m = d->dma.cpu;
    const bool data = op != FLUSH_EXT;
    const bool rw = op == READ_EXT || op == WRITE_EXT;
    if (p[CI] || p[SACT] || (p[TFD] & (BUSY | DRQ)) ||
        (p[SSTS] & 0xf0f) != 0x103U || (p[CMD] & (RUNNING | RECEIVING)) != (RUNNING | RECEIVING)) {
        return SCENE_BLOCK_IO;
    }
    memset(m->fis, 0, sizeof(m->fis));
    m->fis[0] = 0x27; /* Register Host to Device FIS */
    m->fis[1] = 0x80;
    m->fis[2] = op;
    if (rw) {
        m->fis[7] = 0x40;
        for (unsigned i = 0; i < 3; ++i) {
            m->fis[4 + i] = (uint8_t)(lba >> (8 * i));
            m->fis[8 + i] = (uint8_t)(lba >> (8 * (i + 3)));
        }
        m->fis[12] = 1;
    }
    if (in) {
        memcpy(m->payload, in, SCENE_BLOCK_SIZE);
    } else {
        memset(m->payload, 0, SCENE_BLOCK_SIZE);
    }
    m->prd = (struct descriptor){d->dma.bus + offsetof(struct page, payload), 0,
        SCENE_BLOCK_SIZE - 1};
    m->list[0] = (struct header){
        .flags = (uint16_t)(5U | (op == WRITE_EXT ? 64U : 0U)), .entries = data ? 1 : 0,
        .table = d->dma.bus + offsetof(struct page, fis)
    };
    const uint64_t flags = scene_arch_interrupts_save();
    const uint32_t stale = acknowledge(d) | __atomic_exchange_n(&d->events, 0, __ATOMIC_ACQ_REL);
    if (stale & (FAILED | LINK_CHANGE)) {
        scene_arch_interrupts_restore(flags);
        return SCENE_BLOCK_IO;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    p[CI] = 1;
    scene_arch_interrupts_restore(flags);
    const uint64_t start = scene_clock_monotonic_ns();
    while (!complete(d)) {
        const uint64_t now = scene_clock_monotonic_ns();
        if (now - start >= IO_NS) {
            return SCENE_BLOCK_TIMEOUT;
        }
        if (scene_thread_can_wait() && d->msi) {
            (void)scene_thread_wait_until(&d->wake, complete, d, now + UINT64_C(20000000));
        } else if (now - start >= UINT64_C(200000) && scene_thread_can_wait()) {
            (void)scene_thread_sleep_until(now + UINT64_C(1000000));
        } else {
            scene_arch_cpu_relax();
        }
    }
    const uint64_t saved = scene_arch_interrupts_save();
    const uint32_t events = acknowledge(d) | __atomic_exchange_n(&d->events, 0, __ATOMIC_ACQ_REL);
    scene_arch_interrupts_restore(saved);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if ((events & (FAILED | LINK_CHANGE)) || p[CI] || (p[TFD] & (DEVICE_FAULT | BUSY | DRQ | ERROR)) ||
        p[SERR] || (p[SSTS] & 0xf0f) != 0x103U ||
        m->list[0].transferred != (data ? SCENE_BLOCK_SIZE : 0U)) {
        return SCENE_BLOCK_IO;
    }
    return SCENE_BLOCK_OK;
}

static enum scene_block_result identify(struct controller *d) {
    const enum scene_block_result status = issue(d, IDENTIFY, 0, 0);
    if (status != SCENE_BLOCK_OK) {
        return status;
    }
    const uint16_t *id = ((const struct page *)d->dma.cpu)->payload;
    for (unsigned i = 0; i < 20; ++i) {
        if (((const uint8_t *)id)[20U + (i ^ 1U)] != d->serial[i]) {
            return SCENE_BLOCK_ABSENT;
        }
    }
    /* DMA, LBA, valid word 83, 48-bit addressing and FLUSH CACHE EXT.
     * The block API requires logical sectors of exactly 512 bytes. */
    const uint64_t sectors = id[100] | ((uint64_t)id[101] << 16) |
        ((uint64_t)id[102] << 32) | ((uint64_t)id[103] << 48);
    if ((id[0] & 0x8000U) || (id[49] & 0x300U) != 0x300U ||
        (id[83] & 0xe400U) != 0x6400U || (id[106] & 0xd000U) == 0x5000U ||
        !sectors || sectors > (UINT64_C(1) << 48) || (d->sectors && sectors != d->sectors)) {
        return SCENE_BLOCK_INVALID;
    }
    d->sectors = sectors;
    return SCENE_BLOCK_OK;
}

static enum scene_block_result command(struct controller *d, uint8_t op, uint64_t sector,
        uint8_t *out, const uint8_t *in) {
    if (!d->online || !scene_arch_interrupts_enabled() || scene_cpu_current()) {
        return SCENE_BLOCK_ABSENT;
    }
    if (sector >= d->sectors) {
        return SCENE_BLOCK_RANGE;
    }
    const enum scene_block_result result = issue(d, op, sector, in);
    if (result == SCENE_BLOCK_OK) {
        if (out) {
            memcpy(out, ((const struct page *)d->dma.cpu)->payload, SCENE_BLOCK_SIZE);
        }
        return result;
    }
    /* Never replay a write on ambiguous completion. A later request may
     * proceed only after a clean reset and fresh identification. */
    d->online = false;
    if (reset(d) && launch(d) && identify(d) == SCENE_BLOCK_OK) {
        d->online = true;
        scene_log_line("AHCI reset and disk re-identification complete");
    } else {
        (void)stop_engines(d);
        (void)scene_pci_master(d->owner, false);
        scene_log_line("AHCI offline, retaining DMA until safe shutdown");
    }
    return result;
}

static enum scene_block_result read_one(void *ctx, uint64_t sector, uint8_t *out) {
    return command(ctx, READ_EXT, sector, out, 0);
}

static enum scene_block_result write_one(void *ctx, uint64_t sector, const uint8_t *in) {
    return command(ctx, WRITE_EXT, sector, 0, in);
}

static enum scene_block_result flush(void *ctx) {
    return command(ctx, FLUSH_EXT, 0, 0, 0);
}

static bool release(struct controller *d) {
    const bool stopped = !d->port || reset(d);
    if ((d->master && !scene_pci_master(d->owner, false)) || !stopped ||
        (d->msi && !scene_pci_msi_detach(d->owner)) ||
        (d->dma.cpu && !scene_pci_dma_free(d->owner, &d->dma)) ||
        !scene_pci_release(d->owner)) {
        scene_log_line("AHCI resources retained after failed shutdown");
        return false;
    }
    *d = (struct controller){0};
    return true;
}

static enum scene_block_result bind(struct controller *d, struct scene_block_device *out) {
    const struct scene_pci_function *f = adapter();
    if (!f || !(d->owner = scene_pci_claim(f))) {
        return SCENE_BLOCK_ABSENT;
    }
    enum scene_block_result result = SCENE_BLOCK_IO;
    const uint64_t bytes = scene_pci_bar_size(d->owner, 5);
    if (bytes >= (PORT + STRIDE) * sizeof(uint32_t) && bytes <= SCENE_PAGE_SIZE * 2U &&
        (d->host = scene_pci_region(d->owner, 5, 0, bytes)) && eligible(d, bytes) && reset(d) &&
        scene_pci_dma_allocate(d->owner, 1, 1, &d->dma) &&
        ((d->host[CAP] & (1U << 31)) || !((d->dma.bus + d->dma.size - 1U) >> 32))) {
        d->msi = scene_pci_msi_attach(d->owner, interrupt, d);
        if (launch(d)) {
            result = identify(d);
            if (result == SCENE_BLOCK_OK) {
                d->online = true;
                *out = (struct scene_block_device){d->sectors, d, read_one, write_one, flush};
                d->bound = out;
                scene_log_line(d->msi ? "AHCI: MSI ready" : "AHCI: polling ready");
                scene_log_u64("AHCI sectors: ", d->sectors);
                return SCENE_BLOCK_OK;
            }
        }
    }
    return release(d) ? result : SCENE_BLOCK_IO;
}

enum scene_block_result scene_ahci_probe(const char *serial, struct scene_block_device *out) {
    if (!serial || !*serial || !out || disk.owner || !scene_clock_ready() ||
        !scene_thread_bootstrap() || scene_block_active()) {
        return SCENE_BLOCK_INVALID;
    }
    uint8_t expected[20];
    size_t i = 0;
    for (; i < sizeof(expected) && serial[i]; ++i) {
        expected[i] = (uint8_t)serial[i];
    }
    if (serial[i] || !scene_thread_preempt_disable()) {
        return SCENE_BLOCK_INVALID;
    }
    memset(expected + i, ' ', sizeof(expected) - i);
    memcpy(disk.serial, expected, sizeof(expected));
    const enum scene_block_result result = bind(&disk, out);
    (void)scene_thread_preempt_enable();
    return result;
}

uint64_t scene_ahci_interrupts(void) {
    return __atomic_load_n(&disk.interrupts, __ATOMIC_RELAXED);
}

bool scene_ahci_close(struct scene_block_device *device) {
    if (!device || !scene_thread_bootstrap() || scene_block_active() ||
        disk.bound != device || device->context != &disk || !scene_thread_preempt_disable()) {
        return false;
    }
    const bool ok = release(&disk);
    if (ok) {
        *device = (struct scene_block_device){0};
    }
    (void)scene_thread_preempt_enable();
    return ok;
}
