#include <scene/abi.h>
#include <scene/clock.h>
#include <scene/process.h>
#include <scene/thread.h>

#include "process_internal.h"
#include "ipc_internal.h"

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
        default:
            return -SCENE_ENOSYS;
    }
}
