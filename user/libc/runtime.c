#include <scene.h>
#include <string.h>

int64_t scene_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    register uint64_t fourth __asm__("r10") = d;
    int64_t result;
    __asm__ volatile ("int $0x81" : "=a"(result)
        : "a"(number), "D"(a), "S"(b), "d"(c), "r"(fourth) : "memory", "cc");
    return result;
}

_Noreturn void _Exit(int code) {
    (void)scene_call(SCENE_SYS_EXIT, (uint32_t)code, 0, 0, 0);
    __builtin_trap();
}

int64_t getpid(void) {
    return scene_call(SCENE_SYS_GETPID, 0, 0, 0, 0);
}

int64_t getppid(void) {
    return scene_call(SCENE_SYS_GETPPID, 0, 0, 0, 0);
}

int64_t spawn(size_t argc, const char *const *argv) {
    return scene_call(SCENE_SYS_SPAWN, argc, (uintptr_t)argv, 0, 0);
}

int64_t waitpid(uint64_t pid, struct scene_exit_status *status) {
    return scene_call(SCENE_SYS_WAIT, pid, (uintptr_t)status, 0, 0);
}

int64_t write(int fd, const void *data, size_t size) {
    return scene_call(SCENE_SYS_WRITE, (uint32_t)fd, (uintptr_t)data, size, 0);
}

int puts(const char *text) {
    size_t left = strlen(text);
    while (left != 0) {
        const int64_t count = write(1, text, left);
        if (count <= 0) {
            return -1;
        }
        text += count;
        left -= (size_t)count;
    }
    return write(1, "\n", 1) == 1 ? 0 : -1;
}

int64_t send_message(uint64_t pid, const void *bytes, size_t size, uint64_t deadline) {
    return scene_call(SCENE_SYS_SEND, pid, (uintptr_t)bytes, size, deadline);
}

int64_t receive_message(struct scene_message *message, uint64_t deadline) {
    return scene_call(SCENE_SYS_RECEIVE, (uintptr_t)message, deadline, 0, 0);
}
