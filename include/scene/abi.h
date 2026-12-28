#ifndef SCENE_ABI_H
#define SCENE_ABI_H

#include <stdint.h>

/* SceneOS x86-64: int 0x81, number in RAX, arguments in RDI, RSI, RDX,
 * R10, R8 and R9, result or negative error in RAX. Integer-only ABI. */
#define SCENE_SYS_EXIT 1
#define SCENE_SYS_GETPID 2
#define SCENE_SYS_YIELD 3
#define SCENE_SYS_CLOCK_NS 4
#define SCENE_SYS_SEND 5
#define SCENE_SYS_RECEIVE 6
#define SCENE_SYS_ALLOW_SENDER 7
#define SCENE_SYS_SPAWN 8
#define SCENE_SYS_WAIT 9
#define SCENE_SYS_WRITE 10
#define SCENE_SYS_GETPPID 11

#define SCENE_ARG_MAX 16U
#define SCENE_ARG_LENGTH 128U
struct scene_exit_status {
    int32_t code;
    uint32_t fault; /* Zero for exit, otherwise vector + 1 (including #DE). */
    uint64_t error;
    uintptr_t address; /* CR2 for #PF, otherwise faulting instruction. */
};

#define SCENE_MESSAGE_MAX 128U
struct scene_message {
    uint64_t sender;
    uint64_t size;
    uint8_t bytes[SCENE_MESSAGE_MAX];
};

#define SCENE_ENOENT 2
#define SCENE_ESRCH 3
#define SCENE_E2BIG 7
#define SCENE_ENOEXEC 8
#define SCENE_EBADF 9
#define SCENE_ECHILD 10
#define SCENE_EAGAIN 11
#define SCENE_EACCES 13
#define SCENE_EFAULT 14
#define SCENE_EINVAL 22
#define SCENE_ENOSPC 28
#define SCENE_ENOSYS 38
#define SCENE_EMSGSIZE 90
#define SCENE_ETIMEDOUT 110
#define SCENE_ECANCELED 125

#endif
