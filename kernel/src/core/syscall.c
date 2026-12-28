#include <scene/abi.h>
#include <scene/clock.h>
#include <scene/display.h>
#include <scene/process.h>
#include <scene/program.h>
#include <scene/thread.h>
#include <scene/vfs.h>

#include "process_internal.h"
#include "ipc_internal.h"

int64_t scene_syscall(uint64_t number, uint64_t a, uint64_t b, uint64_t c,
    uint64_t d, uint64_t e, uint64_t f) {
    switch (number) {
        case SCENE_SYS_EXIT:
            scene_process_exit((int32_t)a);
        case SCENE_SYS_GETPID:
            return (int64_t)scene_process_current();
        case SCENE_SYS_YIELD:
            return scene_thread_yield() ? 0 : -1;
        case SCENE_SYS_CLOCK_NS:
            return (int64_t)scene_clock_monotonic_ns();
        case SCENE_SYS_MAP_ANON:
        case SCENE_SYS_UNMAP:
            return (b | c | d | e | f) != 0 ? -SCENE_EINVAL : scene_process_memory(number, a);
        case SCENE_SYS_SLEEP_UNTIL: {
            const enum scene_wait_result result = scene_thread_sleep_until(a);
            return result == SCENE_WAIT_SATISFIED ? 0 :
                result == SCENE_WAIT_CANCELLED ? -SCENE_ECANCELED : -SCENE_EINVAL;
        }
        case SCENE_SYS_SEND:
            return scene_ipc_send(a, b, c, d);
        case SCENE_SYS_RECEIVE:
            return scene_ipc_receive(a, b);
        case SCENE_SYS_ALLOW_SENDER:
            return scene_ipc_allow(a, b);
        case SCENE_SYS_SPAWN:
            return scene_program_spawn_user(a, b, false, 0, 0);
        case SCENE_SYS_SPAWN_IO:
            return scene_program_spawn_user(a, b, true, c, d);
        case SCENE_SYS_WAIT:
        case SCENE_SYS_TRY_WAIT:
            return scene_process_wait_user(a, b, number == SCENE_SYS_WAIT);
        case SCENE_SYS_DISPLAY:
        case SCENE_SYS_PRESENT:
        case SCENE_SYS_INPUT:
        case SCENE_SYS_INPUT_RAW:
        case SCENE_SYS_WINDOW_PARENT:
            return scene_display_call(number, a, b);
        case SCENE_SYS_WRITE:
        case SCENE_SYS_OPEN:
        case SCENE_SYS_READ:
        case SCENE_SYS_CLOSE:
        case SCENE_SYS_SEEK:
        case SCENE_SYS_LIST:
        case SCENE_SYS_LIST_EX:
        case SCENE_SYS_FS_REVISION:
        case SCENE_SYS_FS_GUARDED:
        case SCENE_SYS_DIR_INDEX:
        case SCENE_SYS_CHDIR:
        case SCENE_SYS_GETCWD:
        case SCENE_SYS_MKDIR:
        case SCENE_SYS_UNLINK:
        case SCENE_SYS_RMDIR:
        case SCENE_SYS_STAT:
        case SCENE_SYS_RENAME:
        case SCENE_SYS_PUBLISH:
        case SCENE_SYS_DUP2:
        case SCENE_SYS_PIPE:
        case SCENE_SYS_POLL:
            return scene_vfs_call(number, a, b, c, d);
        case SCENE_SYS_GETPPID:
            return (int64_t)scene_process_parent();
        default:
            return -SCENE_ENOSYS;
    }
}
