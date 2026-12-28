#include <scene/abi.h>
#include <scene/clock.h>
#include <scene/process.h>
#include <scene/thread.h>

#include "process_internal.h"

int64_t scene_syscall(uint64_t number, uint64_t a, uint64_t b, uint64_t c,
    uint64_t d, uint64_t e, uint64_t f) {
    (void)b;
    (void)c;
    (void)d;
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
        default:
            return -SCENE_ENOSYS;
    }
}
