#include "program.h"
#include "address_space.h"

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

static bool malformed(const struct scene_boot_info *info, const struct scene_file_image *file) {
    static struct scene_initramfs fs;
    if (scene_initramfs_mount(&fs, info->initramfs, info->initramfs_size - 1U) ||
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

static bool tree(const struct scene_file_image *file) {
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
            return scene_thread_count() == 1U;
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
    if (!tree(file) || scene_physical_free_pages() != free || scene_heap_allocated_bytes() != heap) {
        return false;
    }
    if (!tree(file) || scene_physical_free_pages() != free || scene_heap_allocated_bytes() != heap) {
        return false;
    }
    scene_log_line("ELF64 process trees and orphan reclamation: verified");
    const struct scene_key_event pressed = {
        .code = SCENE_KEY_A, .modifiers = SCENE_KEY_MODIFIER_SHIFT, .pressed = true
    };
    const struct scene_key_event released = {.code = SCENE_KEY_A};
    const struct scene_key_event next = {.code = SCENE_KEY_B, .pressed = true};
    return scene_input_pending() == 0 && scene_input_push_key(&pressed) &&
        scene_input_push_key(&released) && scene_input_push_key(&next);
}
