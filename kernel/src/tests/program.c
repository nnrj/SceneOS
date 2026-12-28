#include "program.h"

#include <scene/heap.h>
#include <scene/input.h>
#include <scene/log.h>
#include <scene/physical.h>
#include <scene/process.h>
#include <scene/thread.h>
#include <scene/timer.h>

static bool malformed(const struct scene_boot_info *info, const struct scene_file_image *file) {
    static struct scene_initramfs fs;
    if (scene_initramfs_mount(&fs, info->initramfs, info->initramfs_size - 1U) ||
        fs.count != 0 || scene_initramfs_mount(&fs, file->bytes, file->size) ||
        scene_initramfs_mount(&fs, info->initramfs, 100U)) {
        return false;
    }
    if (file->size < 176U) {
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
        {111, 0xff}, {112, 3}, {137, 0}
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
    return scene_heap_free(bytes);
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
