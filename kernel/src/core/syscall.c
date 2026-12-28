#include <scene/abi.h>
#include <scene/clock.h>
#include <scene/process.h>
#include <scene/program.h>
#include <scene/serial.h>
#include <scene/thread.h>

#include "process_internal.h"
#include "ipc_internal.h"

static int64_t write_console(uint64_t fd, uintptr_t address, size_t size) {
    if (fd != 1U && fd != 2U) {
        return -SCENE_EBADF;
    }
    if (size == 0) {
        return 0;
    }
    char bytes[512];
    const size_t count = size < sizeof(bytes) ? size : sizeof(bytes);
    if (!scene_space_read(scene_space_current(), address, bytes, count)) {
        return -SCENE_EFAULT;
    }
    (void)scene_thread_preempt_disable();
    for (size_t i = 0; i < count; ++i) {
        if (bytes[i] == '\n') {
            scene_serial_write_char('\r');
        }
        scene_serial_write_char(bytes[i]);
    }
    (void)scene_thread_preempt_enable();
    return (int64_t)count;
}

int64_t scene_syscall(uint64_t number, uint64_t a, uint64_t b, uint64_t c,
    uint64_t d, uint64_t e, uint64_t f) {
    (void)e;
    (void)f;
    switch (number) {
        case SCENE_SYS_EXIT:
            scene_process_exit((int32_t)a);
        case SCENE_SYS_GETPID:
            return (int64_t)scene_process_current();
        case SCENE_SYS_YIELD:
            return scene_thread_yield() ? 0 : -1;
        case SCENE_SYS_CLOCK_NS:
            return (int64_t)scene_clock_monotonic_ns();
        case SCENE_SYS_SEND:
            return scene_ipc_send(a, b, c, d);
        case SCENE_SYS_RECEIVE:
            return scene_ipc_receive(a, b);
        case SCENE_SYS_ALLOW_SENDER:
            return scene_ipc_allow(a, b);
        case SCENE_SYS_SPAWN:
            return scene_program_spawn_user(a, b);
        case SCENE_SYS_WAIT:
            return scene_process_wait_user(a, b);
        case SCENE_SYS_WRITE:
            return write_console(a, b, c);
        case SCENE_SYS_GETPPID:
            return (int64_t)scene_process_parent();
        default:
            return -SCENE_ENOSYS;
    }
}
