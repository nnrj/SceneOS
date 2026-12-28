#include "block.h"

#include <scene/arch.h>
#include <scene/ata.h>
#include <scene/clock.h>
#include <scene/log.h>
#include <scene/thread.h>
#include <scene/timer.h>

#define TEST_SECTORS 8192U

struct request {
    const struct scene_block_device *device;
    uint64_t lba;
    bool passed;
};

static void transfer(void *context) {
    struct request *request = context;
    uint8_t bytes[2U * SCENE_BLOCK_SIZE];
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        bytes[i] = (uint8_t)(i * 17U + request->lba);
    }
    if (scene_block_write(request->device, request->lba, 2, bytes) != SCENE_BLOCK_OK ||
        scene_block_flush(request->device) != SCENE_BLOCK_OK || !scene_thread_yield()) {
        return;
    }
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        bytes[i] = 0;
    }
    if (scene_block_read(request->device, request->lba, 2, bytes) != SCENE_BLOCK_OK) {
        return;
    }
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        if (bytes[i] != (uint8_t)(i * 17U + request->lba)) {
            return;
        }
    }
    request->passed = scene_arch_interrupts_enabled() && scene_thread_preempt_depth() == 0;
}

bool scene_block_self_test(void) {
    if (!scene_fat_self_test()) {
        return false;
    }
    scene_log_line("FAT32 disk full, damaged directories and mirror rejection: verified");
    if (!scene_journal_self_test()) {
        return false;
    }
    scene_log_line("FAT32 rollback, interrupted replay and damage rejection: verified");
    struct scene_block_device disk;
    const enum scene_block_result result = scene_ata_probe("SCENEOS-TEST-0001", &disk);
    if (result != SCENE_BLOCK_OK || disk.blocks != TEST_SECTORS) {
        scene_log_u64("ATA probe error: ", result);
        return false;
    }
    uint8_t bytes[SCENE_BLOCK_SIZE];
    static const char marker[] = "SceneOS disposable block test";
    if (scene_block_read(&disk, 0, 1, bytes) != SCENE_BLOCK_OK) {
        return false;
    }
    for (size_t i = 0; i < sizeof(marker); ++i) {
        if (bytes[i] != (uint8_t)marker[i]) {
            return false;
        }
    }
    scene_log_line("ATA PIO test device and sector signature: verified");
    if (scene_block_read(&disk, 0, 0, bytes) != SCENE_BLOCK_INVALID ||
        scene_block_read(&disk, 1, SCENE_BLOCK_BATCH + 1U, bytes) != SCENE_BLOCK_INVALID ||
        scene_block_write(&disk, UINT64_MAX, 2, bytes) != SCENE_BLOCK_RANGE ||
        scene_block_write(&disk, TEST_SECTORS - 1U, 2, bytes) != SCENE_BLOCK_RANGE ||
        scene_block_read(&disk, TEST_SECTORS, 1, bytes) != SCENE_BLOCK_RANGE ||
        scene_ata_probe("wrong-device", &disk) != SCENE_BLOCK_ABSENT) {
        return false;
    }
    scene_log_line("Block range and device identity rejection: verified");
    struct request work[2] = {{&disk, 63, false}, {&disk, TEST_SECTORS - 2U, false}};
    scene_thread_id ids[2];
    if (!scene_thread_preemption_start(1) ||
        !scene_thread_create(transfer, &work[0], &ids[0]) ||
        !scene_thread_create(transfer, &work[1], &ids[1])) {
        return false;
    }
    const uint64_t start = scene_timer_ticks();
    const uint64_t began = scene_clock_monotonic_ns();
    for (size_t i = 0; i < 2U; ++i) {
        while (!scene_thread_reap(ids[i])) {
            if (scene_timer_ticks() - start >= 800U || !scene_thread_yield()) {
                return false;
            }
        }
        if (!work[i].passed) {
            return false;
        }
    }
    if (scene_clock_monotonic_ns() - began >= UINT64_C(500000000)) {
        scene_log_line("ATA PIO delayed writes: observed");
    }
    scene_log_line("ATA PIO worker writes, cache flush and readback: verified");
    return scene_thread_preemption_stop() && scene_thread_count() == 1U;
}
