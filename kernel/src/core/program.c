#include <scene/audio.h>
#include <scene/console.h>
#include <scene/image.h>
#include <scene/heap.h>
#include <scene/display.h>
#include <scene/log.h>
#include <scene/nic.h>
#include <scene/entropy.h>
#include <scene/process.h>
#include <scene/program.h>
#include <scene/slab.h>
#include <scene/thread.h>
#include <scene/vfs.h>
#include <scene/usb.h>
#include "request_internal.h"
#if defined(SCENEOS_PROGRAM_SELF_TEST)
#include "../tests/program.h"
#endif

static struct scene_initramfs root;
static scene_pid init;
static scene_pid network;
static scene_pid automation;

static int64_t launch(size_t argc, const char *const *argv, const struct scene_streams *streams) {
    const struct scene_file_image *image = scene_vfs_executable(argv[0]);
    if (image == 0) {
        return -SCENE_ENOENT;
    }
    const bool from_init = init != 0 && scene_process_current() == init;
    const bool desktop = from_init && image == scene_initramfs_open(&root, "/bin/desktop", true);
    if (from_init && scene_display_lost() && !streams &&
            image == scene_initramfs_open(&root, "/bin/sh", true) && !scene_vfs_recover_console()) {
        return -SCENE_ENODEV;
    }
    /* Compare resolved immutable images, including launches via relative paths. */
    const bool responder = image == scene_initramfs_open(&root, "/bin/intent", true);
    if (responder && streams) {
        return -SCENE_EACCES;
    }
    enum scene_process_profile profile = responder ? SCENE_PROCESS_RESPONDER : SCENE_PROCESS_NATIVE;
    /* The immutable package manager embeds the same static linker.
     * Direct spawn of ld-scene or a file on /data grants no such access. */
    if (image == scene_initramfs_open(&root, "/bin/pkg", true)) {
        profile = SCENE_PROCESS_LINKER;
    } else if (scene_elf_interpreted(image)) {
        if (responder || desktop) {
            return -SCENE_ENOEXEC;
        }
        image = scene_initramfs_open(&root, SCENE_INTERPRETER, true);
        if (!image) {
            return -SCENE_ENOEXEC;
        }
        profile = SCENE_PROCESS_LINKER;
    }
    if (!scene_thread_preempt_disable()) {
        return -SCENE_EINVAL;
    }
    scene_pid pid;
    const bool launched = scene_process_spawn_streams(scene_elf_load, image,
        argc, argv, streams, profile, &pid);
    if (launched && desktop) {
        if (!scene_service_desktop(pid)) {
            scene_panic("Cannot register desktop");
        }
        scene_display_grant(pid);
    }
    (void)scene_thread_preempt_enable();
    return launched ? (int64_t)pid : -SCENE_ENOEXEC;
}

int64_t scene_program_spawn_user(size_t argc, uintptr_t argv,
    bool redirect, uint64_t input, uint64_t output) {
    if (argc == 0 || argc > SCENE_ARG_MAX) {
        return -SCENE_E2BIG;
    }
    const scene_space_id space = scene_space_current();
    uintptr_t pointers[SCENE_ARG_MAX];
    const char *args[SCENE_ARG_MAX];
    if (!scene_space_read(space, argv, pointers, argc * sizeof(uintptr_t))) {
        return -SCENE_EFAULT;
    }
    const struct scene_streams streams = {input, output};
    if (redirect && !scene_files_valid_streams(scene_process_files(), input, output)) {
        return -SCENE_EBADF;
    }
    /* A full vector can consume half a kernel stack. Keep its owned copy
     * on the heap until launch copies the arguments to the new stack. */
    char (*strings)[SCENE_ARG_LENGTH] = scene_heap_allocate(argc * SCENE_ARG_LENGTH, 8);
    if (strings == 0) {
        return -SCENE_ENOMEM;
    }
    int64_t result;
    for (size_t i = 0; i < argc; ++i) {
        args[i] = strings[i];
        size_t j = 0;
        for (; j < SCENE_ARG_LENGTH; ++j) {
            if (!scene_space_read(space, pointers[i] + j, &strings[i][j], 1)) {
                result = -SCENE_EFAULT;
                goto done;
            }
            if (strings[i][j] == 0) {
                break;
            }
        }
        if (j == SCENE_ARG_LENGTH) {
            result = -SCENE_E2BIG;
            goto done;
        }
    }
    result = launch(argc, args, redirect ? &streams : 0);
done:
    if (!scene_heap_free(strings)) {
        scene_panic("Lost user argument copy");
    }
    return result;
}

bool scene_program_boot(const struct scene_boot_info *info) {
    if (!scene_initramfs_mount(&root, info->initramfs, info->initramfs_size)) {
        return false;
    }
    scene_log_line("Boot initramfs: ready");
    scene_vfs_init(&root, info->disk);
    const char *mode = 0;
    if (info->console) {
        if (scene_console_start()) {
            mode = "console";
            scene_log_line("COM1 input: IRQ 4 ready");
        } else {
            mode = "idle";
            scene_log_line("No console input available");
        }
    }
    if (!scene_thread_preemption_start(2)) {
        return false;
    }
    if (!scene_vfs_start()) {
        (void)scene_thread_preemption_stop();
        return false;
    }
#if defined(SCENEOS_PROGRAM_SELF_TEST)
    if (!scene_program_self_test(info, &root)) {
        scene_panic("ELF64 and initramfs self-test failed");
    }
#endif
    const char *args[] = {"/bin/init", mode};
    const int64_t pid = launch(mode != 0 ? 2U : 1U, args, 0);
    if (pid < 0) {
        scene_vfs_abort_start();
        (void)scene_thread_preemption_stop();
        return false;
    }
    init = (scene_pid)pid;
    if (!scene_service_publish(SCENE_SERVICE_INIT, init)) {
        scene_panic("Cannot register init");
    }
    const char *automation_args[] = {"/bin/aid"};
    const int64_t aid = launch(1, automation_args, 0);
    if (aid <= 0 || !scene_service_publish(SCENE_SERVICE_AUTOMATION, (scene_pid)aid)) {
        scene_panic("Cannot start automation service");
    }
    automation = (scene_pid)aid;
    (void)scene_entropy_start();
    if (info->network) {
        const char *daemon[] = {"/bin/netd"};
        if (scene_nic_start(info->network)) {
            const int64_t service = launch(1, daemon, 0);
            if (service > 0) {
                network = (scene_pid)service;
                scene_nic_publish(network);
                if (!scene_service_publish(SCENE_SERVICE_NETWORK, network)) {
                    scene_panic("Cannot register network service");
                }
            } else {
                (void)scene_nic_stop();
            }
        }
        if (!network) {
            scene_log_line("Network device unavailable");
        }
    }
    if (info->audio && !scene_audio_start()) {
        scene_log_line("HDA output unavailable");
    }
    if (!info->console && info->usb && !scene_usb_start()) {
        scene_log_line("USB input controller unavailable");
    }
    return true;
}

void scene_program_collect(void) {
    scene_audio_collect();
    scene_usb_collect();
    struct scene_exit_status status;
    if (automation && scene_process_try_wait(automation, &status)) {
        automation = 0;
        if (status.fault || status.code ||
            scene_service_lookup(SCENE_SERVICE_AUTOMATION) != -SCENE_ENODEV) {
            scene_log_u64("Automation service fault: ", status.fault);
#if defined(SCENEOS_CHECK_PROGRAM_SLABS)
            scene_panic("Automation service failed");
#endif
        } else {
            scene_log_line("Automation service reaped");
        }
    }
    if (network && scene_process_try_wait(network, &status)) {
        network = 0;
        const bool stopped = scene_nic_stop();
        scene_log_u64("Network service exit: ", (uint32_t)status.code);
        scene_log_u64("Network service fault: ", status.fault);
        if (stopped) {
            scene_log_line("Network DMA released");
        }
#if defined(SCENEOS_NETWORK_SELF_TEST)
        if (!stopped || !scene_entropy_stop() || status.code || status.fault ||
            scene_service_lookup(SCENE_SERVICE_NETWORK) != -SCENE_ENODEV) {
            scene_panic("Network cleanup failed");
        }
#endif
    }
#if defined(SCENEOS_NETWORK_SELF_TEST)
    if (network) {
        return;
    }
#endif
#if defined(SCENEOS_CHECK_PROGRAM_SLABS)
    if (automation) {
        return;
    }
#endif
    if (init != 0 && scene_process_try_wait(init, &status)) {
        init = 0;
        if (status.fault != 0 || status.code != 0) {
            scene_log_u64("Init status: ", (uint32_t)status.code);
            scene_log_u64("Init fault plus one: ", status.fault);
            scene_log_hex("Init fault address: ", status.address);
            scene_panic("Init failed");
        }
#if defined(SCENEOS_CHECK_PROGRAM_SLABS)
#if defined(SCENEOS_AUDIO_SELF_TEST)
        scene_test_audio_results();
#endif
#if defined(SCENEOS_FILES_SELF_TEST)
        scene_test_disk_coverage();
#endif
#if defined(SCENEOS_SHELL_SELF_TEST)
        scene_test_stream_coverage();
#endif
        const struct scene_slab_stats stats = scene_slab_stats();
        if (stats.pages != 0 || stats.objects != 0) {
            scene_panic("Leaked objects after user program exit");
        }
        scene_log_line("Process and file slab reclamation: verified");
#endif
        scene_log_line("Init process reaped");
    }
}
