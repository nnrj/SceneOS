#include "ethernet.h"

#include <scene/clock.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/physical.h>

/* 82540EM legacy descriptors. Poll completion status with interrupts masked.
 * The initial Q35 profile has no routing contract for shared PCI INTx. */
enum {
    CTRL = 0, STATUS = 0x08, ICR = 0xc0, IMC = 0xd8,
    RCTL = 0x100, TCTL = 0x400, TIPG = 0x410,
    RX = 0x2800, TX = 0x3800, HEAD = 0x10, TAIL = 0x18,
    MTA = 0x5200, RAL = 0x5400, RAH = 0x5404,
    COUNT = 32, SIZE = 2048
};

struct rx_descriptor {
    uint64_t address;
    uint16_t length, checksum;
    uint8_t status, errors;
    uint16_t special;
};

struct tx_descriptor {
    uint64_t address;
    uint16_t length;
    uint8_t start_offset, command, status, checksum_offset;
    uint16_t special;
};

struct rings {
    struct rx_descriptor rx[COUNT];
    struct tx_descriptor tx[COUNT];
    uint8_t input[COUNT][SIZE], output[COUNT][SIZE];
};
_Static_assert(sizeof(struct rx_descriptor) == 16 && sizeof(struct tx_descriptor) == 16 &&
    offsetof(struct rings, tx) % 128 == 0, "e1000 DMA layout");

static scene_pci_handle owner;
static struct scene_dma_buffer dma;
static volatile uint32_t *registers;
static unsigned receive_head, transmit_head, transmit_tail;
static bool master, fragment;

#define REG(offset) registers[(offset) / 4]

static bool reset(void) {
    REG(IMC) = UINT32_MAX;
    REG(RCTL) = 0;
    REG(TCTL) = 0;
    (void)REG(STATUS);
    const uint64_t start = scene_clock_monotonic_ns();
    while (scene_clock_monotonic_ns() - start < UINT64_C(10000000)) {
        scene_arch_cpu_relax();
    }
    REG(CTRL) |= 1U << 26;
    const uint64_t began = scene_clock_monotonic_ns();
    while (REG(CTRL) & (1U << 26)) {
        if (scene_clock_monotonic_ns() - began >= UINT64_C(100000000)) {
            return false;
        }
        scene_arch_cpu_relax();
    }
    while (scene_clock_monotonic_ns() - began < UINT64_C(10000000)) {
        scene_arch_cpu_relax();
    }
    REG(IMC) = UINT32_MAX;
    (void)REG(ICR);
    return !(REG(RCTL) & 2U) && !(REG(TCTL) & 2U);
}

static bool stop(void) {
    if (!owner) {
        return true;
    }
    const bool stopped = !registers || reset();
    if ((master && !scene_pci_master(owner, false)) || !stopped ||
        (dma.cpu && !scene_pci_dma_free(owner, &dma)) || !scene_pci_release(owner)) {
        return false;
    }
    owner = 0;
    master = false;
    registers = 0;
    return true;
}

static void ring(unsigned base, uint64_t address) {
    REG(base) = (uint32_t)address;
    REG(base + 4) = (uint32_t)(address >> 32);
    REG(base + 8) = COUNT * 16;
    REG(base + HEAD) = 0;
    REG(base + TAIL) = 0;
}

static bool start(const struct scene_pci_function *f, uint8_t mac[6]) {
    if (owner || f->vendor != 0x8086 || f->device != 0x100e ||
        !(owner = scene_pci_claim(f)) || !(registers = scene_pci_region(owner, 0, 0, 0x6000)) ||
        !reset() || !scene_pci_dma_allocate(owner,
            (sizeof(struct rings) + SCENE_PAGE_SIZE - 1U) / SCENE_PAGE_SIZE, 1, &dma)) {
        return false;
    }
    const uint32_t low = REG(RAL), high = REG(RAH);
    if (!(high & (1U << 31))) {
        return false;
    }
    for (unsigned i = 0; i < 6; ++i) {
        mac[i] = (uint8_t)((i < 4 ? low : high) >> (8 * (i % 4)));
    }
    for (unsigned i = 1; i < 16; ++i) {
        REG(RAH + 8 * i) = 0;
    }
    for (unsigned i = 0; i < 128; ++i) {
        REG(MTA + i * 4) = 0;
    }
    struct rings *r = dma.cpu;
    for (unsigned i = 0; i < COUNT; ++i) {
        r->rx[i].address = dma.bus + offsetof(struct rings, input) + i * SIZE;
    }
    receive_head = transmit_head = transmit_tail = 0;
    fragment = false;
    ring(RX, dma.bus + offsetof(struct rings, rx));
    ring(TX, dma.bus + offsetof(struct rings, tx));
    master = scene_pci_master(owner, true);
    if (!master) {
        return false;
    }
    REG(CTRL) |= 0x40U;
    REG(TIPG) = 10U | (8U << 10) | (6U << 20);
    REG(TCTL) = 2U | 8U | (15U << 4) | (64U << 12);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    REG(RX + TAIL) = COUNT - 1;
    REG(RCTL) = 2U | (1U << 15) | (1U << 26); /* accept broadcasts, strip FCS */
    if (!(REG(TCTL) & 2U) || !(REG(RCTL) & 2U)) {
        return false;
    }
    scene_log_line("e1000: polling ready");
    return true;
}

static bool link(void) {
    return (REG(STATUS) & 2U) != 0;
}

static int receive(uint8_t *bytes) {
    struct rings *r = dma.cpu;
    struct rx_descriptor *p = &r->rx[receive_head];
    const uint8_t status = __atomic_load_n(&p->status, __ATOMIC_ACQUIRE);
    if (!(status & 1U)) {
        return 0;
    }
    int result = -SCENE_EAGAIN;
    if (!fragment && (status & 2U) && !(status & 8U) && !p->errors &&
        p->length >= 14 && p->length <= SCENE_FRAME_MAX) {
        result = p->length;
        memcpy(bytes, r->input[receive_head], (size_t)result);
    }
    fragment = !(status & 2U);
    *p = (struct rx_descriptor){
        .address = dma.bus + offsetof(struct rings, input) + receive_head * SIZE
    };
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    REG(RX + TAIL) = receive_head;
    receive_head = (receive_head + 1U) % COUNT;
    return result;
}

static int transmit(const uint8_t *bytes, unsigned size) {
    struct rings *r = dma.cpu;
    while (transmit_head != transmit_tail) {
        const uint8_t status = __atomic_load_n(&r->tx[transmit_head].status, __ATOMIC_ACQUIRE);
        if (!(status & 1U)) {
            break;
        }
        if (status & 14U) {
            return -SCENE_EIO;
        }
        transmit_head = (transmit_head + 1U) % COUNT;
    }
    const unsigned next = (transmit_tail + 1U) % COUNT;
    if (next == transmit_head) {
        return -SCENE_EAGAIN;
    }
    memcpy(r->output[transmit_tail], bytes, size);
    r->tx[transmit_tail] = (struct tx_descriptor){
        .address = dma.bus + offsetof(struct rings, output) + transmit_tail * SIZE,
        .length = (uint16_t)size, .command = 11 /* EOP, IFCS, RS */
    };
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    transmit_tail = next;
    REG(TX + TAIL) = next;
    return (int)size;
}

static uint64_t interrupts(void) {
    return 0;
}

const struct ethernet e1000 = {start, stop, link, receive, transmit, interrupts};
