#include <scene.h>
#include <string.h>

static volatile unsigned char bss[8193];
static volatile uint64_t initialized = 0x1020304050607080ULL;

static int64_t child(const char *mode) {
    const char *args[] = {"/bin/lifecycle", mode};
    return spawn(2, args);
}

int main(int argc, char **argv) {
    if (argc != 2 || argv[argc] != 0 || initialized != 0x1020304050607080ULL) {
        return 1;
    }
    for (size_t i = 0; i < sizeof(bss); ++i) {
        if (bss[i] != 0) {
            return 2;
        }
        bss[i] = 0x5a;
    }
    initialized = (uint64_t)getpid();
    if (strcmp(argv[1], "child") == 0) {
        const uint64_t end = (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) + 25000000U;
        if (sleep_until(UINT64_MAX) != -SCENE_EINVAL || sleep_until(0) ||
            sleep_until(end) ||
            (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) < end) {
            return 10;
        }
        puts("User monotonic sleep: verified");
        const uint64_t parent = (uint64_t)getppid();
        if (parent == 0 || waitpid(parent, 0) != -SCENE_ECHILD ||
            send_message(parent, "hello", 6, 0) != 6) {
            return 3;
        }
        return 37;
    }
    if (strcmp(argv[1], "fault") == 0) {
        *(volatile uint8_t *)(uintptr_t)0x400000 = 0;
        return 4;
    }
    if (strcmp(argv[1], "orphan") == 0) {
        while (getppid() != 0) {
            (void)scene_call(SCENE_SYS_YIELD, 0, 0, 0, 0);
        }
        puts("Adopted user child completed");
        return 0;
    }
    const char *missing[] = {"/bin/missing"};
    const char *invalid[] = {(const char *)UINTPTR_MAX};
    if (scene_call(SCENE_SYS_DISPLAY, 0, 0, 0, 0) != -SCENE_EACCES ||
        scene_call(SCENE_SYS_INPUT, 0, 0, 0, 0) != -SCENE_EACCES ||
        scene_call(SCENE_SYS_INPUT_RAW, 0, 0, 0, 0) != -SCENE_EACCES ||
        scene_call(SCENE_SYS_PRESENT, 0, 0, 0, 0) != -SCENE_EACCES ||
        scene_call(SCENE_SYS_WINDOW_PARENT, 0, 0, 0, 0) != -SCENE_EACCES) {
        return 9;
    }
    if (spawn(1, missing) != -SCENE_ENOENT || spawn(1, invalid) != -SCENE_EFAULT ||
        spawn(SCENE_ARG_MAX + 1, missing) != -SCENE_E2BIG) {
        return 5;
    }
    const int64_t pid = child("child");
    struct scene_message message;
    struct scene_exit_status status;
    if (pid <= 0 || receive_message(&message, UINT64_MAX) != 6 ||
        message.sender != (uint64_t)pid || memcmp(message.bytes, "hello", 6) != 0 ||
        waitpid((uint64_t)pid, (struct scene_exit_status *)UINTPTR_MAX) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_TRY_WAIT, (uint64_t)pid, UINTPTR_MAX, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_TRY_WAIT, (uint64_t)pid, (uintptr_t)&status, 0, 0) != pid ||
        status.code != 37 || status.fault != 0 ||
        scene_call(SCENE_SYS_TRY_WAIT, (uint64_t)pid, 0, 0, 0) != -SCENE_ECHILD ||
        waitpid((uint64_t)pid, 0) != -SCENE_ECHILD) {
        return 6;
    }
    const int64_t bad = child("fault");
    if (bad <= pid || waitpid((uint64_t)bad, &status) != bad || status.fault != 15 ||
        status.address != 0x400000 || (status.error & 7U) != 7U ||
        initialized != (uint64_t)getpid() || bss[8192] != 0x5a) {
        return 7;
    }
    puts("User parent received child IPC and recovered fault status");
    const int64_t orphan = child("orphan");
    return orphan > 0 && scene_call(SCENE_SYS_TRY_WAIT, (uint64_t)orphan, 0, 0, 0) == 0 ? 0 : 8;
}
