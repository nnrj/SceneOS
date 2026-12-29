#include <scene/ata.h>
#include <scene/clock.h>
#include <scene/log.h>
#include <scene/thread.h>
#include "../../core/thread_internal.h"

#define DATA 0x1f0U
#define COUNT 0x1f2U
#define LBA_LOW 0x1f3U
#define LBA_MID 0x1f4U
#define LBA_HIGH 0x1f5U
#define DEVICE 0x1f6U
#define STATUS 0x1f7U
#define CONTROL 0x3f6U
#define BUSY 0x80U
#define READY 0x40U
#define FAULT 0x20U
#define DRQ 0x08U
#define ERROR 0x01U
#define PROBE_NS UINT64_C(250000000)
#define IO_NS UINT64_C(2000000000)

static uint8_t in8(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void out8(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static void settle(void) {
    for (unsigned i = 0; i < 4U; ++i) {
        (void)in8(CONTROL);
    }
}

static enum scene_block_result poll(bool data, bool command, uint64_t limit) {
    const uint64_t start = scene_clock_monotonic_ns();
    uint8_t status;
    do {
        status = in8(STATUS);
        if (status == 0 || status == 0xffU) {
            return SCENE_BLOCK_ABSENT;
        }
        if ((status & BUSY) == 0) {
            if (command && (status & (ERROR | FAULT)) != 0) {
                scene_log_hex("ATA command failed, status: ", status);
                scene_log_hex("ATA error register: ", in8(0x1f1U));
                return SCENE_BLOCK_IO;
            }
            if ((status & READY) != 0 && ((status & DRQ) != 0) == data) {
                return SCENE_BLOCK_OK;
            }
        }
        const uint64_t now = scene_clock_monotonic_ns();
        if (now - start > UINT64_C(200000) && scene_thread_can_wait()) {
            (void)scene_thread_sleep_until(now + UINT64_C(1000000));
        } else {
            __asm__ volatile ("pause");
        }
    } while (scene_clock_monotonic_ns() - start < limit);
    scene_log_hex(data ? "ATA data timeout, status: " : "ATA ready timeout, status: ", status);
    scene_log_u64("ATA elapsed ns: ", scene_clock_monotonic_ns() - start);
    return SCENE_BLOCK_TIMEOUT;
}

static void read_sector(uint8_t *bytes) {
    for (size_t i = 0; i < SCENE_BLOCK_SIZE; i += 2U) {
        uint16_t word;
        __asm__ volatile ("inw %1, %0" : "=a"(word) : "Nd"((uint16_t)DATA));
        bytes[i] = (uint8_t)word;
        bytes[i + 1U] = (uint8_t)(word >> 8U);
    }
}

static enum scene_block_result issue(uint64_t lba, uint8_t command) {
    out8(DEVICE, (uint8_t)(0xe0U | ((lba >> 24U) & 0x0fU)));
    settle();
    const enum scene_block_result idle = poll(false, false, IO_NS);
    if (idle != SCENE_BLOCK_OK) {
        return idle;
    }
    out8(COUNT, 1);
    out8(LBA_LOW, (uint8_t)lba);
    out8(LBA_MID, (uint8_t)(lba >> 8U));
    out8(LBA_HIGH, (uint8_t)(lba >> 16U));
    out8(STATUS, command);
    settle();
    return poll(command != 0xe7U, true, IO_NS);
}

static enum scene_block_result read_one(void *context, uint64_t lba, uint8_t *bytes) {
    (void)context;
    const enum scene_block_result result = issue(lba, 0x20U);
    if (result != SCENE_BLOCK_OK) {
        return result;
    }
    read_sector(bytes);
    settle();
    return poll(false, true, IO_NS);
}

static enum scene_block_result write_one(void *context, uint64_t lba, const uint8_t *bytes) {
    (void)context;
    const enum scene_block_result result = issue(lba, 0x30U);
    if (result != SCENE_BLOCK_OK) {
        return result;
    }
    for (size_t i = 0; i < SCENE_BLOCK_SIZE; i += 2U) {
        const uint16_t word = (uint16_t)(bytes[i] | (uint16_t)(bytes[i + 1U] << 8U));
        __asm__ volatile ("outw %0, %1" : : "a"(word), "Nd"((uint16_t)DATA));
    }
    settle();
    return poll(false, true, IO_NS);
}

static enum scene_block_result flush(void *context) {
    (void)context;
    return issue(0, 0xe7U);
}

static enum scene_block_result identify(const char *serial, struct scene_block_device *device) {
    if (in8(STATUS) == 0xffU) {
        return SCENE_BLOCK_ABSENT;
    }
    out8(CONTROL, 2); /* polling mode, no device interrupt */
    out8(DEVICE, 0xa0U);
    settle();
    enum scene_block_result result = poll(false, false, PROBE_NS);
    if (result != SCENE_BLOCK_OK) {
        return result;
    }
    out8(COUNT, 0);
    out8(LBA_LOW, 0);
    out8(LBA_MID, 0);
    out8(LBA_HIGH, 0);
    out8(STATUS, 0xecU);
    settle();
    result = poll(true, true, PROBE_NS);
    if (result != SCENE_BLOCK_OK) {
        return result;
    }
    uint8_t id[SCENE_BLOCK_SIZE];
    read_sector(id);
    settle();
    result = poll(false, true, PROBE_NS);
    if (result != SCENE_BLOCK_OK) {
        return result;
    }
    for (size_t i = 0; i < 20U; ++i) {
        const uint8_t expected = *serial != 0 ? (uint8_t)*serial++ : (uint8_t)' ';
        if (id[20U + (i ^ 1U)] != expected) {
            return SCENE_BLOCK_ABSENT;
        }
    }
    const uint64_t sectors = (uint64_t)id[120] | ((uint64_t)id[121] << 8U) |
        ((uint64_t)id[122] << 16U) | ((uint64_t)id[123] << 24U);
    if (*serial != 0 || (id[99] & 2U) == 0 || sectors == 0 || sectors > (1U << 28U) ||
        (id[213] & 0xd0U) == 0x50U) {
        return SCENE_BLOCK_INVALID;
    }
    device->blocks = sectors;
    device->context = 0;
    device->read = read_one;
    device->write = write_one;
    device->flush = flush;
    return SCENE_BLOCK_OK;
}

enum scene_block_result scene_ata_probe(const char *serial, struct scene_block_device *device) {
    if (serial == 0 || serial[0] == 0 || device == 0 || !scene_clock_ready() ||
        !scene_thread_bootstrap() || scene_block_active() || !scene_thread_preempt_disable()) {
        return SCENE_BLOCK_INVALID;
    }
    const enum scene_block_result result = identify(serial, device);
    (void)scene_thread_preempt_enable();
    return result;
}
