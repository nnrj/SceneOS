#include "program.h"
#include "address_space.h"
#include "../memory/regions.h"

#include <scene/heap.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/process.h>
#include <scene/thread.h>
#include <scene/timer.h>

/* The lifecycle executable has three PT_LOADs followed by a PT_TLS with
 * a >4 KiB template and >8 KiB of zero storage. Use the actual program
 * headers for both the normal and the backwards-compatible no-TLS case. */
#define TLS_PH (64U + 3U * 56U)

static bool tls_layout(const struct scene_file_image *image, uint8_t *bytes) {
    const uint64_t free = scene_physical_free_pages();
    const size_t heap = scene_heap_allocated_bytes();
    const size_t tables = scene_paging_owned_table_count();
    size_t required[2];
    for (size_t present = 0; present <= 1U; ++present) {
        bytes[TLS_PH] = present ? 7 : 0;
        struct scene_image_start start = {.thread_pointer = UINTPTR_MAX};
        scene_space_id space;
        if (!scene_space_create(&space) || !scene_elf_load(space, image, &start)) {
            return false;
        }
        required[present] = free - scene_physical_free_pages();
        const uintptr_t tp = start.thread_pointer;
        uint64_t physical, flags;
        uintptr_t self;
        if (present && (tp == 0 || (tp & 4095U) != 0 ||
            !scene_space_read(space, tp, &self, sizeof(self)) || self != tp ||
            scene_space_query(space, tp + SCENE_PAGE_SIZE, &physical, &flags) ||
            scene_space_query(space, tp - 5U * SCENE_PAGE_SIZE, &physical, &flags))) {
            return false;
        }
        for (size_t i = 0; present && i <= 4U; ++i) {
            if (!scene_space_query(space, tp - i * SCENE_PAGE_SIZE, &physical, &flags) ||
                flags != (SCENE_PAGE_USER | SCENE_PAGE_WRITABLE)) {
                return false;
            }
        }
        if ((!present && tp != 0) || !scene_space_destroy(space) ||
            scene_physical_free_pages() != free || scene_heap_allocated_bytes() != heap ||
            scene_paging_owned_table_count() != tables) {
            return false;
        }
    }
    if (required[1] != required[0] + 8U) { /* five leaves, three page tables */
        return false;
    }
    /* Fail each allocation after the ELF loads, then check the owner rolled
     * back the entire unpublished space and left the caller's PID intact. */
    for (size_t budget = required[0]; budget < required[1]; ++budget) {
        scene_pid pid = UINT64_MAX;
        scene_test_space_allocation_limit(budget);
        const bool result = scene_process_spawn(scene_elf_load, image, &pid);
        scene_test_space_allocation_limit(SIZE_MAX);
        if (result || pid != UINT64_MAX || scene_process_count() != 0 ||
            scene_physical_free_pages() != free || scene_heap_allocated_bytes() != heap ||
            scene_paging_owned_table_count() != tables) {
            return false;
        }
    }
    scene_log_line("ELF64 TLS guard pages, legacy image and allocation rollback: verified");
    return true;
}

/* A zero-byte newc record, sufficient for testing paths and indices. */
static size_t record(uint8_t *p, const char *name) {
    size_t n = 0;
    for (size_t i = 0; i < 110; ++i) {
        p[i] = i < 6 ? (uint8_t)"070701"[i] : (uint8_t)'0';
    }
    p[18] = '8'; /* 0100000 regular */
    p[45] = '1'; /* one hard link */
    do {
        p[110 + n] = (uint8_t)name[n];
    } while (name[n++]);
    p[100] = (uint8_t)"0123456789abcdef"[n >> 4];
    p[101] = (uint8_t)"0123456789abcdef"[n & 15U];
    return (110U + n + 3U) & ~(size_t)3U;
}

static bool archive_tree(struct scene_initramfs *fs) {
    uint8_t data[640] = {0};
    char name[SCENE_PATH_MAX];
    const char *file = "share/test", *nested = "share/test/a";
    for (unsigned i = 0; i < 3; ++i) {
        size_t n = record(data, i ? file : nested);
        n += record(data + n, i == 1 ? nested : file);
        n += record(data + n, "TRAILER!!!");
        if (scene_initramfs_mount(fs, data, n) || fs->count || fs->nodes) {
            return false;
        }
    }
    size_t n = record(data, nested);
    n += record(data + n, "share/test.h");
    n += record(data + n, "share/test/b");
    n += record(data + n, "TRAILER!!!");
    if (!scene_initramfs_mount(fs, data, n) || fs->count != 3 || fs->nodes != 5 ||
        !scene_initramfs_child(fs, "/share/test", 1, name) || name[0] != 'b' || name[1] ||
        scene_initramfs_child(fs, "/share", 2, name) || scene_initramfs_open(fs, "/share/test", false) ||
        !scene_initramfs_open(fs, "/share/test/b", false)) {
        return false;
    }
    fs->count = fs->nodes = 0;
    scene_log_line("Archive directory conflicts and unordered entries verified");
    return true;
}

/* Exercise the last valid ordinal and one entry over each independent
 * bound. Keep the synthetic archive off the kernel stack. */
static bool archive_capacity(struct scene_initramfs *fs, bool directories) {
    static uint8_t bytes[(SCENE_INITRAMFS_FILES + 2U) * 128U];
    _Static_assert(SCENE_INITRAMFS_DIRS < SCENE_INITRAMFS_FILES && SCENE_INITRAMFS_FILES < 1000U,
        "three-digit capacity test names");
    const size_t limit = directories ? SCENE_INITRAMFS_DIRS - 1U : SCENE_INITRAMFS_FILES;
    char item[] = "/share/x000/a";
    char name[SCENE_PATH_MAX];
    if (!directories) item[11] = 0;
    size_t used = 0;
    for (size_t i = 0; i <= limit; ++i) {
        item[8] = (char)('0' + i / 100U);
        item[9] = (char)('0' + i / 10U % 10U);
        item[10] = (char)('0' + i % 10U);
        used += record(bytes + used, item + 1);
        if (i + 1U == limit) {
            size_t total = used + record(bytes + used, "TRAILER!!!");
            if (!scene_initramfs_mount(fs, bytes, total) || fs->count != limit ||
                fs->nodes != limit + (directories ? SCENE_INITRAMFS_DIRS : 1U) ||
                !scene_initramfs_open(fs, item, false) ||
                !scene_initramfs_child(fs, "/share", i, name) || name[0] != 'x' ||
                name[1] != item[8] || name[2] != item[9] || name[3] != item[10] || name[4] ||
                scene_initramfs_child(fs, "/share", limit, name)) return false;
            fs->count = fs->nodes = 0;
        }
    }
    used += record(bytes + used, "TRAILER!!!");
    return !scene_initramfs_mount(fs, bytes, used) && !fs->count && !fs->nodes;
}

static bool malformed(const struct scene_boot_info *info, const struct scene_file_image *file) {
    static struct scene_initramfs fs;
    if (!archive_capacity(&fs, false) || !archive_capacity(&fs, true)) return false;
    scene_log_line("Archive file and directory capacity and rollback verified");
    if (!archive_tree(&fs) || scene_initramfs_mount(&fs, info->initramfs, info->initramfs_size - 1U) ||
        fs.count != 0 || scene_initramfs_mount(&fs, file->bytes, file->size) ||
        scene_initramfs_mount(&fs, info->initramfs, 100U)) {
        return false;
    }
    if (file->size < TLS_PH + 56U || file->bytes[TLS_PH] != 7U || file->bytes[56] != 4U) {
        return false;
    }
    uint8_t *bytes = scene_heap_allocate(file->size, 8);
    if (bytes == 0) {
        return false;
    }
    for (size_t i = 0; i < file->size; ++i) {
        bytes[i] = file->bytes[i];
    }
    const struct scene_file_image image = {bytes, file->size};
    const size_t allocated = scene_heap_allocated_bytes();
    const uint64_t free = scene_physical_free_pages();
    scene_pid pid = UINT64_MAX;
    /* Built ELF has 64-byte Ehdr followed by 56-byte program headers. */
    static const struct {
        size_t offset;
        uint8_t value;
    } corrupt[] = {
        {0, 0}, {4, 1}, {5, 2}, {16, 3}, {18, 3}, {26, 0xff}, {39, 0xff},
        {54, 0}, {57, 0xff}, {64, 3}, {68, 7}, {72, 1}, {87, 0xff}, {103, 0xff},
        {111, 0xff}, {112, 3}, {137, 0},
        /* Duplicate TLS, flags, file offset, alignment mismatch, address,
         * extent, size bound, non-power-of-two and over-page alignment. */
        {120, 7}, {TLS_PH + 4, 5}, {TLS_PH + 15, 0xff}, {TLS_PH + 8, 1},
        {TLS_PH + 23, 0xff}, {TLS_PH + 33, 0x70}, {TLS_PH + 42, 2},
        {TLS_PH + 48, 3}, {TLS_PH + 49, 0x20}, {TLS_PH + 17, 0xfe}
    };
    for (size_t i = 0; i < sizeof(corrupt) / sizeof(corrupt[0]); ++i) {
        const size_t index = corrupt[i].offset;
        const uint8_t saved = bytes[index];
        bytes[index] = corrupt[i].value;
        if (saved == bytes[index] || scene_process_spawn(scene_elf_load, &image, &pid) ||
            pid != UINT64_MAX || scene_process_count() != 0 ||
            scene_physical_free_pages() != free || scene_heap_allocated_bytes() != allocated) {
            return false;
        }
        bytes[index] = saved;
    }
    return tls_layout(&image, bytes) && scene_heap_free(bytes);
}

static bool region_rollback(void) {
    scene_space_id space;
    struct scene_regions regions = {0};
    if (!scene_space_create(&space)) {
        return false;
    }
    const size_t tables = scene_paging_owned_table_count();
    const uint64_t free = scene_physical_free_pages();
    /* A new PML4 branch plus three leaves. Fail every frame allocation. */
    for (size_t budget = 0; budget < 6U; ++budget) {
        scene_test_space_allocation_limit(budget);
        const int64_t result = scene_region_map(space, &regions, 8193);
        scene_test_space_allocation_limit(SIZE_MAX);
        if (result != -SCENE_ENOMEM || regions.committed != 0 || regions.bytes[0] != 0 ||
            scene_paging_owned_table_count() != tables || scene_physical_free_pages() != free) {
            return false;
        }
    }
    const int64_t first = scene_region_map(space, &regions, 8193);
    const uintptr_t base = (uintptr_t)first;
    uint64_t physical, flags;
    const uint64_t rw = SCENE_PAGE_USER | SCENE_PAGE_WRITABLE;
    if (first <= 0 || regions.committed != 12288U || free - scene_physical_free_pages() != 6U ||
        scene_space_query(space, base - 1U, &physical, &flags) ||
        scene_space_query(space, base + 12288U, &physical, &flags)) {
        return false;
    }
    for (size_t i = 0; i < 3U; ++i) {
        if (!scene_space_query(space, base + i * SCENE_PAGE_SIZE, &physical, &flags) ||
            flags != rw) {
            return false;
        }
    }
    /* A bad span cannot partially revoke the first page. A sealed
     * read-only page cannot be upgraded to executable. */
    if (scene_region_seal(space, &regions, base + 1, 4096, SCENE_LINK_READ) != -SCENE_EINVAL ||
        scene_region_seal(space, &regions, base, 4095, SCENE_LINK_EXEC) != -SCENE_EINVAL ||
        scene_region_seal(space, &regions, base, 16384, SCENE_LINK_READ) != -SCENE_EINVAL ||
        scene_region_seal(space, &regions, base + 4096, 4096, SCENE_LINK_READ) ||
        scene_region_seal(space, &regions, base, 8192, SCENE_LINK_EXEC) != -SCENE_EACCES ||
        !scene_space_query(space, base, &physical, &flags) || flags != rw ||
        !scene_space_query(space, base + 4096, &physical, &flags) || flags != SCENE_PAGE_USER ||
        scene_region_seal(space, &regions, base, 4096, SCENE_LINK_EXEC) ||
        !scene_space_query(space, base, &physical, &flags) ||
        flags != (SCENE_PAGE_USER | SCENE_PAGE_EXECUTABLE)) {
        return false;
    }
    scene_log_line("Linker seal bounds, overlap rollback and immutable permissions: verified");
    if (scene_region_unmap(space, &regions, base) != 0 ||
        scene_physical_free_pages() != free || scene_paging_owned_table_count() != tables) {
        return false;
    }
    /* An existing image can occupy a guard or payload page. Never remove
     * its page while rolling back our partial attempt at the same address. */
    const uintptr_t collisions[] = {base - SCENE_PAGE_SIZE, base, base + SCENE_PAGE_SIZE,
        base + 3U * SCENE_PAGE_SIZE};
    for (size_t i = 0; i < sizeof(collisions) / sizeof(collisions[0]); ++i) {
        const uintptr_t address = collisions[i];
        const uint64_t rx = SCENE_PAGE_USER | SCENE_PAGE_EXECUTABLE;
        uint64_t saved;
        if (!scene_space_map(space, address, rx, &i, sizeof(i)) ||
            !scene_space_query(space, address, &saved, &flags)) {
            return false;
        }
        const int64_t other = scene_region_map(space, &regions, 8193);
        if (other <= first || scene_region_unmap(space, &regions, base) != -SCENE_EINVAL ||
            scene_region_unmap(space, &regions, (uintptr_t)other) != 0 ||
            !scene_space_query(space, address, &physical, &flags) || physical != saved ||
            flags != rx || !scene_space_unmap(space, address) || regions.committed != 0 ||
            scene_physical_free_pages() != free || scene_paging_owned_table_count() != tables) {
            return false;
        }
    }
    /* Exercise the full budget on the QEMU test machine. The final byte
     * consumes one page. Check that a failed request leaves it reusable. */
    const int64_t a = scene_region_map(space, &regions, SCENE_REGION_MAX);
    const int64_t b = scene_region_map(space, &regions, SCENE_REGION_MAX - 4096U);
    if (a != first || b <= first || regions.committed != SCENE_REGION_BUDGET - 4096U ||
        scene_region_map(space, &regions, 4097) != -SCENE_ENOMEM) {
        return false;
    }
    const int64_t last = scene_region_map(space, &regions, 1);
    return last > b && regions.committed == SCENE_REGION_BUDGET &&
        scene_region_map(space, &regions, 1) == -SCENE_ENOMEM &&
        scene_region_unmap(space, &regions, (uintptr_t)b) == 0 &&
        scene_region_unmap(space, &regions, (uintptr_t)last) == 0 &&
        scene_region_unmap(space, &regions, (uintptr_t)a) == 0 &&
        regions.committed == 0 && scene_physical_free_pages() == free &&
        scene_paging_owned_table_count() == tables && scene_space_destroy(space);
}

static bool tree(const struct scene_file_image *file) {
    const size_t baseline = scene_thread_count();
    const char *args[] = {"/bin/lifecycle", "parent"};
    scene_pid pid;
    if (!scene_process_spawn_args(scene_elf_load, file, 2, args, &pid)) {
        return false;
    }
    const uint64_t start = scene_timer_ticks();
    bool collected = false;
    do {
        struct scene_exit_status status;
        if (!collected && scene_process_try_wait(pid, &status)) {
            if (status.code != 0 || status.fault != 0) {
                scene_log_u64("Lifecycle test code: ", (uint32_t)status.code);
                return false;
            }
            collected = true;
        }
        scene_process_reap_orphans();
        if (collected && scene_process_count() == 0) {
            return scene_thread_count() == baseline;
        }
    } while (scene_thread_idle_once() != SCENE_IDLE_INVALID && scene_timer_ticks() - start < 300U);
    return false;
}

bool scene_program_self_test(const struct scene_boot_info *info,
    const struct scene_initramfs *root) {
    const struct scene_file_image *file = scene_initramfs_open(root, "/bin/lifecycle", true);
    const size_t heap = scene_heap_allocated_bytes();
    const uint64_t free = scene_physical_free_pages();
    if (file == 0 || scene_initramfs_open(root, "/bin/../bin/init", true) != 0 ||
        scene_initramfs_open(root, "/share/pinyin.bin", false) == 0 ||
        scene_initramfs_open(root, "/share/pinyin.bin", true) != 0 ||
        !malformed(info, file) || scene_heap_allocated_bytes() != heap ||
        scene_physical_free_pages() != free) {
        return false;
    }
    scene_log_line("Rejected malformed initramfs and ELF64 images");
    const size_t tables = scene_paging_owned_table_count();
    if (!region_rollback() || scene_physical_free_pages() != free ||
        scene_heap_allocated_bytes() != heap || scene_paging_owned_table_count() != tables) {
        return false;
    }
    scene_log_line("Anonymous page rollback and image collision protection: verified");
    if (!tree(file) || scene_physical_free_pages() != free || scene_heap_allocated_bytes() != heap) {
        return false;
    }
    if (!tree(file) || scene_physical_free_pages() != free || scene_heap_allocated_bytes() != heap) {
        return false;
    }
    if (scene_paging_owned_table_count() != tables) {
        return false;
    }
    scene_log_line("ELF64 process trees and orphan reclamation: verified");
    const struct scene_key_event pressed = {
        .code = SCENE_KEY_A, .modifiers = SCENE_KEY_MODIFIER_SHIFT, .pressed = true
    };
    const struct scene_key_event released = {.code = SCENE_KEY_A};
    const struct scene_key_event next = {.code = SCENE_KEY_B, .pressed = true};
    struct scene_pointer_event point = {.absolute = true, .delta_x = -1};
    if (scene_input_push_pointer(&point)) {
        return false;
    }
    point.delta_x = UINT16_MAX + 1;
    if (scene_input_push_pointer(&point)) {
        return false;
    }
    point.delta_x = UINT16_MAX;
    if (scene_input_pending() || !scene_input_push_key(&pressed) ||
        !scene_input_push_key(&released) || !scene_input_push_key(&next) ||
        !scene_input_push_pointer(&point)) {
        return false;
    }
    point.delta_x = 0;
    if (!scene_input_push_pointer(&point)) {
        return false;
    }
    point.delta_y = UINT16_MAX;
    return scene_input_push_pointer(&point);
}
