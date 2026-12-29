#include "block.h"
#include "../drivers/virtio_pci.h"

#include <scene/ahci.h>
#include <scene/arch.h>
#include <scene/ata.h>
#include <scene/boot.h>
#include <scene/clock.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/thread.h>
#include <scene/timer.h>
#include <scene/heap.h>
#include <scene/physical.h>
#include <scene/paging.h>
#include <scene/virtio_block.h>

#define TEST_SECTORS 8192U

extern bool scene_test_block_pending(void);
extern bool scene_test_block_balanced(uint32_t mask);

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

static bool ring_indices(void) {
    struct virtio_pci v = {.msix = true};
    struct virtio_ring ring = {0};
    struct virtio_queue q = {
        .ring = &ring, .count = 8, .submitted = 1, .consumed = UINT16_MAX
    };
    ring.used.entries[7] = (struct virtio_used){2, 513};
    ring.used.entries[0] = (struct virtio_used){3, 1};
    ring.used.index = 1;
    struct virtio_used used;
    if (!virtio_ready(&q) || !virtio_take(&v, &q, &used) || used.id != 2 || used.size != 513 ||
            !virtio_take(&v, &q, &used) || used.id != 3 || used.size != 1 ||
            virtio_ready(&q) || virtio_take(&v, &q, &used)) {
        return false;
    }
    ring.used.index = 2;
    if (virtio_take(&v, &q, &used)) {
        return false;
    }
    q.submitted = 2;
    ring.used.entries[1].id = 8;
    return !virtio_take(&v, &q, &used);
}

static void read_header(void *context) {
    struct request *r = context;
    uint8_t bytes[SCENE_BLOCK_SIZE];
    r->passed = scene_cpu_current() == r->lba &&
        scene_block_read(r->device, 0, 1, bytes) == SCENE_BLOCK_OK &&
        bytes[0] == 'S' && bytes[1] == 'c' && scene_thread_preempt_depth() == 0;
}

static bool read_on_aps(const struct scene_block_device *device) {
    scene_thread_id ids[SCENE_BOOT_MAX_CPUS];
    struct request requests[SCENE_BOOT_MAX_CPUS];
    const uint32_t mask = scene_thread_parallel_cpus();
    for (size_t cpu = 1; cpu < SCENE_BOOT_MAX_CPUS; ++cpu) {
        const uint32_t bit = UINT32_C(1) << cpu;
        requests[cpu] = (struct request){device, cpu, false};
        if ((mask & bit) && !scene_thread_create_parallel(read_header, &requests[cpu],
            SCENE_THREAD_PRIORITY_NORMAL, bit, &ids[cpu])) {
            return false;
        }
    }
    for (size_t cpu = 1; cpu < SCENE_BOOT_MAX_CPUS; ++cpu) {
        if (!(mask & (UINT32_C(1) << cpu))) {
            continue;
        }
        const uint64_t start = scene_timer_ticks();
        while (!scene_thread_reap(ids[cpu])) {
            if (scene_timer_ticks() - start > 300U || !scene_thread_yield()) {
                return false;
            }
        }
        if (!requests[cpu].passed) {
            return false;
        }
    }
    return scene_test_block_balanced(mask | 1U);
}

struct queue_probe {
    struct scene_wait_queue gate;
    scene_thread_id owner;
    bool released;
    unsigned step;
    bool failed;
};

static bool released(void *context) {
    return ((const struct queue_probe *)context)->released;
}

static enum scene_block_result trace(void *context, unsigned sector) {
    struct queue_probe *p = context;
    /* One batch, one barrier, a failed second sector, then fresh I/O. */
    static const unsigned expected[] = {1, 2, 3, 0, 4, 5, 7};
    if (p->step >= sizeof(expected) / sizeof(expected[0]) || expected[p->step++] != sector ||
        scene_cpu_current() || !scene_arch_interrupts_enabled() || scene_thread_preempt_depth()) {
        p->failed = true;
        return SCENE_BLOCK_INVALID;
    }
    if (sector == 1) {
        p->owner = scene_thread_current();
        while (!scene_thread_wait(&p->gate, released, p)) {
        }
    }
    if (p->owner != scene_thread_current()) {
        p->failed = true;
    }
    return sector == 5 ? SCENE_BLOCK_IO : SCENE_BLOCK_OK;
}

static enum scene_block_result trace_write(void *context, uint64_t sector, const uint8_t *data) {
    return data[0] == sector ? trace(context, (unsigned)sector) : SCENE_BLOCK_INVALID;
}

static enum scene_block_result trace_read(void *context, uint64_t sector, uint8_t *data) {
    data[0] = 123;
    return trace(context, (unsigned)sector);
}

static enum scene_block_result trace_flush(void *context) {
    return trace(context, 0);
}

static void submit_probe(void *context) {
    struct request *r = context;
    uint8_t data[3U * SCENE_BLOCK_SIZE] = {0};
    if (r->lba == 0) {
        r->passed = scene_block_flush(r->device) == SCENE_BLOCK_OK;
    } else if (r->lba == 7) {
        r->passed = scene_block_read(r->device, 7, 1, data) == SCENE_BLOCK_OK && data[0] == 123;
    } else {
        for (size_t i = 0; i < 3; ++i) {
            data[i * SCENE_BLOCK_SIZE] = (uint8_t)(r->lba + i);
        }
        r->passed = scene_block_write(r->device, r->lba, 3, data) ==
            (r->lba == 4 ? SCENE_BLOCK_IO : SCENE_BLOCK_OK);
    }
}

static bool blocked(scene_thread_id id) {
    struct scene_thread_info info;
    const uint64_t start = scene_timer_ticks();
    while (scene_thread_get_info(id, &info)) {
        if (info.state == SCENE_THREAD_BLOCKED) {
            return true;
        }
        if (info.state == SCENE_THREAD_EXITED || scene_timer_ticks() - start >= 100 ||
            !scene_thread_yield()) {
            break;
        }
    }
    return false;
}

static bool queue_order(void) {
    struct queue_probe probe = {0};
    const struct scene_block_device device = {
        .blocks = 8, .context = &probe, .read = trace_read, .write = trace_write, .flush = trace_flush
    };
    struct request requests[4] = {
        {&device, 1, false}, {&device, 0, false}, {&device, 4, false}, {&device, 7, false}
    };
    scene_thread_id ids[4];
    if (!scene_block_start(&device)) {
        return false;
    }
    for (size_t i = 0; i < 4; ++i) {
        if (!scene_thread_create(submit_probe, &requests[i], &ids[i]) || !blocked(ids[i])) {
            return false;
        }
    }
    const uint64_t start = scene_timer_ticks();
    while (!scene_wait_queue_pending(&probe.gate)) {
        if (scene_timer_ticks() - start >= 100 || !scene_thread_yield()) {
            return false;
        }
    }
    if (probe.step != 1 || scene_block_stop(&device) ||
        !scene_thread_cancel_wait(probe.owner) || !blocked(probe.owner) ||
        !scene_thread_cancel_wait(ids[0]) || !blocked(ids[0]) ||
        !scene_thread_cancel_wait(ids[1]) || !blocked(ids[1])) {
        return false;
    }
    const uint64_t flags = scene_arch_interrupts_save();
    probe.released = true;
    const bool notified = scene_wait_queue_wake_one(&probe.gate);
    scene_arch_interrupts_restore(flags);
    for (size_t i = 0; i < 4; ++i) {
        while (!scene_thread_reap(ids[i])) {
            if (scene_timer_ticks() - start >= 200 || !scene_thread_yield()) {
                return false;
            }
        }
        if (!requests[i].passed) {
            return false;
        }
    }
    return notified && probe.step == 7 && !probe.failed && scene_test_block_balanced(1U) &&
        scene_block_stop(&device) && !scene_block_active() && scene_thread_count() == 1;
}

static bool probe_readonly(void) {
    struct scene_block_device disk;
    uint8_t bytes[SCENE_BLOCK_SIZE] = {0};
    if (scene_virtio_block_probe("SCENEOS-PROBE-0001", &disk) != SCENE_BLOCK_OK ||
            disk.blocks != 256 || disk.write || disk.flush ||
            scene_block_write(&disk, 0, 1, bytes) != SCENE_BLOCK_READ_ONLY ||
            scene_block_read(&disk, 0, 1, bytes) != SCENE_BLOCK_OK || bytes[0] != 'S') {
        scene_log_line("Virtio read-only protection failed");
        return false;
    }
    struct scene_block_device copy = disk;
    if (scene_virtio_block_close(&copy)) {
        return false;
    }
    const enum scene_block_result error = scene_block_read(&disk, 71, 1, bytes);
    if (error != SCENE_BLOCK_IO || bytes[0] != 'S' ||
            scene_block_read(&disk, 70, 1, bytes) != SCENE_BLOCK_OK || bytes[0] ||
            !scene_virtio_block_close(&disk)) {
        scene_log_u64("Virtio read error result: ", error);
        return false;
    }
    scene_log_line("Virtio read-only, injected EIO and reset: verified");
    return true;
}

bool scene_block_self_test(enum scene_disk_kind kind) {
    const bool virtio = kind == SCENE_DISK_VIRTIO;
    const bool ahci = kind == SCENE_DISK_AHCI;
    if (!virtio && !ahci && kind != SCENE_DISK_ATA) {
        return false;
    }
    if (!scene_fat_self_test()) {
        return false;
    }
    scene_log_line("FAT32 disk full, damaged directories and mirror rejection: verified");
    if (!scene_journal_self_test()) {
        return false;
    }
    scene_log_line("FAT32 rollback, interrupted replay and damage rejection: verified");
    struct scene_block_device disk;
    const size_t heap = scene_heap_allocated_bytes();
    const size_t tables = scene_paging_owned_table_count();
    const uint64_t pages = scene_physical_free_pages();
    if (virtio && (!ring_indices() || !probe_readonly() ||
            scene_virtio_block_probe("wrong-device", &disk) != SCENE_BLOCK_ABSENT ||
            heap != scene_heap_allocated_bytes() || tables != scene_paging_owned_table_count() ||
            pages != scene_physical_free_pages())) {
        scene_log_line("Virtio mismatched disk cleanup failed");
        return false;
    }
    if (ahci && (scene_ahci_probe("wrong-device", &disk) != SCENE_BLOCK_ABSENT ||
            heap != scene_heap_allocated_bytes() || tables != scene_paging_owned_table_count() ||
            pages != scene_physical_free_pages())) {
        scene_log_line("AHCI mismatched disk cleanup failed");
        return false;
    }
    const char *serial = "SCENEOS-TEST-0001";
    const enum scene_block_result result = virtio ? scene_virtio_block_probe(serial, &disk) :
        ahci ? scene_ahci_probe(serial, &disk) : scene_ata_probe(serial, &disk);
    if (result != SCENE_BLOCK_OK || disk.blocks != TEST_SECTORS) {
        scene_log_u64("Block probe error: ", result);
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
    scene_log_line(virtio ? "Virtio block test device and sector signature: verified" :
        ahci ? "AHCI test device and sector signature: verified" :
        "ATA PIO test device and sector signature: verified");
    if (ahci) {
        struct scene_block_device copy = disk;
        uint8_t original[SCENE_BLOCK_SIZE];
        memcpy(original, bytes, sizeof(original));
        if (scene_ahci_close(&copy) || scene_ahci_probe(serial, &copy) != SCENE_BLOCK_INVALID ||
            scene_block_read(&disk, 71, 1, bytes) != SCENE_BLOCK_IO ||
            memcmp(bytes, original, sizeof(original)) ||
            scene_block_read(&disk, 0, 1, bytes) != SCENE_BLOCK_OK ||
            memcmp(bytes, original, sizeof(original)) ||
            scene_block_write(&disk, 72, 1, bytes) != SCENE_BLOCK_IO ||
            scene_block_read(&disk, 72, 1, bytes) != SCENE_BLOCK_OK) {
            return false;
        }
        for (size_t i = 0; i < sizeof(bytes); ++i) {
            if (bytes[i]) {
                return false;
            }
        }
        scene_log_line("AHCI identity, injected read and write errors and same-disk recovery: verified");
    }
    if (scene_block_read(&disk, 0, 0, bytes) != SCENE_BLOCK_INVALID ||
        scene_block_read(&disk, 1, SCENE_BLOCK_BATCH + 1U, bytes) != SCENE_BLOCK_INVALID ||
        scene_block_write(&disk, UINT64_MAX, 2, bytes) != SCENE_BLOCK_RANGE ||
        scene_block_write(&disk, TEST_SECTORS - 1U, 2, bytes) != SCENE_BLOCK_RANGE ||
        scene_block_read(&disk, TEST_SECTORS, 1, bytes) != SCENE_BLOCK_RANGE ||
        (kind == SCENE_DISK_ATA && scene_ata_probe("wrong-device", &disk) != SCENE_BLOCK_ABSENT)) {
        return false;
    }
    scene_log_line("Block range and device identity rejection: verified");
    struct request work[2] = {{&disk, 63, false}, {&disk, TEST_SECTORS - 2U, false}};
    scene_thread_id ids[2];
    if (scene_block_start(&disk) || !scene_thread_preemption_start(1) || !queue_order()) {
        return false;
    }
    scene_log_line("Block FIFO, barrier, cancellation and failed batch recovery: verified");
    struct scene_block_device other;
    if (!scene_block_start(&disk) ||
        scene_block_start(&disk) || !scene_block_attached(&disk) ||
        scene_ata_probe("wrong-device", &other) != SCENE_BLOCK_INVALID ||
        scene_virtio_block_probe("wrong-device", &other) != SCENE_BLOCK_INVALID ||
        scene_ahci_probe("wrong-device", &other) != SCENE_BLOCK_INVALID ||
        (ahci && scene_ahci_close(&disk)) ||
        (virtio && scene_virtio_block_close(&disk)) ||
        scene_block_read(&disk, 0, 1, bytes) != SCENE_BLOCK_INVALID ||
        !scene_thread_create(transfer, &work[0], &ids[0]) ||
        !scene_thread_create(transfer, &work[1], &ids[1])) {
        return false;
    }
    bool progressed = false;
    const uint64_t start = scene_timer_ticks();
    const uint64_t began = scene_clock_monotonic_ns();
    for (size_t i = 0; i < 2U; ++i) {
        while (!scene_thread_reap(ids[i])) {
            if (!progressed && scene_test_block_pending()) {
                if (scene_block_stop(&disk)) {
                    return false;
                }
                /* A queued request owns a stack buffer until completion.
                 * Cancellation must not release that stack early. */
                progressed = scene_thread_cancel_wait(ids[i]);
            }
            if (scene_timer_ticks() - start >= 800U || !scene_thread_yield()) {
                return false;
            }
        }
        if (!work[i].passed) {
            return false;
        }
    }
    if (scene_clock_monotonic_ns() - began >= UINT64_C(500000000)) {
        scene_log_line(virtio ? "Virtio block delayed writes: observed" :
            ahci ? "AHCI delayed writes: observed" : "ATA PIO delayed writes: observed");
    }
    if (progressed) {
        scene_log_line("Disk wait yielded CPU and retained cancelled buffer: verified");
    }
    if (!read_on_aps(&disk) || !scene_block_stop(&disk) || scene_block_stop(&disk) ||
        scene_block_attached(&disk) || scene_thread_count() != 1U) {
        return false;
    }
    scene_log_u64("Queued block I/O CPU mask: ", scene_thread_parallel_cpus() | 1U);
    if (virtio) {
        for (size_t i = 0; i < 96; ++i) {
            if (scene_block_read(&disk, 0, 1, bytes) != SCENE_BLOCK_OK || bytes[0] != 'S') {
                return false;
            }
        }
        scene_log_u64("Virtio block interrupts: ", scene_virtio_block_interrupts());
        if (!scene_virtio_block_close(&disk) || scene_virtio_block_close(&disk)) {
            return false;
        }
        scene_log_line("Virtio block worker writes, cache flush and readback: verified");
    } else if (ahci) {
        scene_log_u64("AHCI interrupts: ", scene_ahci_interrupts());
        if (!scene_ahci_close(&disk) || scene_ahci_close(&disk) ||
            heap != scene_heap_allocated_bytes() || tables != scene_paging_owned_table_count() ||
            pages != scene_physical_free_pages()) {
            scene_log_line("AHCI teardown failed");
            return false;
        }
        scene_log_line("AHCI worker writes, cache flush and readback: verified");
    } else {
        scene_log_line("ATA PIO worker writes, cache flush and readback: verified");
    }
    return scene_thread_preemption_stop() && scene_thread_count() == 1U;
}
