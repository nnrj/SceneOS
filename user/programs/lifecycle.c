#include <scene.h>
#include <errno.h>
#include <string.h>

static volatile unsigned char bss[8193];
static volatile uint64_t initialized = 0x1020304050607080ULL;
static _Thread_local _Alignas(64) volatile uint8_t seed[4099] = {
    [0] = 0x11, [4096] = 0x32, [4098] = 0x55
};
static _Thread_local _Alignas(256) volatile uint8_t scratch[8193];

static int init_tls(void) {
    const uint8_t key = (uint8_t)getpid();
    if (((uintptr_t)seed & 63U) != 0 || ((uintptr_t)scratch & 255U) != 0 ||
        seed[0] != 0x11 || seed[4095] || seed[4096] != 0x32 || seed[4098] != 0x55 ||
        errno != 0 || close(-1) != -SCENE_EBADF || errno != SCENE_EBADF) {
        return 0;
    }
    seed[0] = key;
    for (size_t i = 0; i < sizeof(scratch); ++i) {
        if (scratch[i] != 0) {
            return 0;
        }
        scratch[i] = (uint8_t)(key + i);
    }
    return scene_call(SCENE_SYS_YIELD, 0, 0, 0, 0) == 0 && errno == SCENE_EBADF;
}

static int check_tls(void) {
    const uint8_t key = (uint8_t)getpid();
    for (size_t i = 0; i < sizeof(scratch); ++i) {
        if (scratch[i] != (uint8_t)(key + i)) {
            return 0;
        }
    }
    return seed[0] == key && seed[4098] == 0x55;
}

static int64_t child(const char *mode) {
    const char *args[] = {"/bin/lifecycle", mode};
    return spawn(2, args);
}

static int region_fault(const char *mode) {
    uint8_t *page = scene_map(1);
    if (!page || page[0] || page[4095]) {
        return 41;
    }
    page[0] = 0xc3;
    if (strcmp(mode, "map-low") == 0) {
        return *(volatile uint8_t *)((uintptr_t)page - 1U);
    }
    if (strcmp(mode, "map-high") == 0) {
        return *(volatile uint8_t *)((uintptr_t)page + 4096U);
    }
    if (strcmp(mode, "map-free") == 0 && scene_unmap(page) == 0) {
        return *(volatile uint8_t *)page;
    }
    if (strcmp(mode, "map-nx") == 0) {
        ((void (*)(void))(uintptr_t)page)();
    }
    return 42;
}

static int regions(void) {
    if (scene_map(0) || errno != SCENE_EINVAL || scene_map(SIZE_MAX) ||
        errno != SCENE_EINVAL || scene_map(SCENE_REGION_MAX + 1U) ||
        scene_unmap((void *)0x400000) != -SCENE_EINVAL ||
        scene_unmap((void *)&initialized) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_MAP_ANON, 1, 1, 0, 0) != -SCENE_EINVAL) {
        return 43;
    }
    uint8_t *page = scene_map(4097);
    if (!page || ((uintptr_t)page & 4095U) != 0 || scene_unmap(page + 1) != -SCENE_EINVAL ||
        scene_unmap(page + 4096) != -SCENE_EINVAL || page[0] || page[8191]) {
        return 44;
    }
    page[0] = 0xac;
    page[4096] = 0x55;
    /* Each peer gets a distinct zero-filled mapping at the same address. */
    const char *modes[] = {"map-low", "map-high", "map-free", "map-nx"};
    const uintptr_t offsets[] = {UINTPTR_MAX, 4096, 0, 0};
    for (size_t i = 0; i < 4; ++i) {
        const int64_t pid = child(modes[i]);
        struct scene_exit_status status;
        if (pid <= 0 || waitpid((uint64_t)pid, &status) != pid || status.fault != 15 ||
            status.address != (uintptr_t)page + offsets[i] ||
            (status.error & 23U) != (i == 3 ? 21U : 4U) ||
            page[0] != 0xac || page[4096] != 0x55) {
            return 45 + (int)i;
        }
    }
    if (scene_unmap(page) || scene_unmap(page) != -SCENE_EINVAL) {
        return 49;
    }
    void *slots[SCENE_REGION_COUNT];
    for (size_t i = 0; i < SCENE_REGION_COUNT; ++i) {
        uint8_t *item = scene_map(4097);
        if (!item || item[0] || item[4096]) {
            return 50;
        }
        slots[i] = item;
        item[0] = (uint8_t)(i + 1U);
    }
    if (slots[0] != page || scene_map(1) || errno != SCENE_ENOSPC ||
        scene_unmap(slots[9]) || scene_map(1) != slots[9] || *(uint8_t *)slots[9]) {
        return 51;
    }
    for (size_t i = SCENE_REGION_COUNT; i != 0; --i) {
        if (scene_unmap(slots[i - 1U])) {
            return 52;
        }
    }
    puts("User anonymous isolation, guards, reuse and NX: verified");
    return 0;
}

int main(int argc, char **argv) {
    if (!init_tls()) {
        return 11;
    }
    if (argc == SCENE_ARG_MAX && argv[argc] == 0) {
        for (int i = 1; i < argc; ++i) {
            if (strlen(argv[i]) != SCENE_ARG_LENGTH - 1U || argv[i][0] != 'a' ||
                argv[i][SCENE_ARG_LENGTH - 2U] != 'a') {
                return 32;
            }
        }
        return 0;
    }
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
    if (strlen(argv[1]) >= 4 && memcmp(argv[1], "map-", 4) == 0) {
        return region_fault(argv[1]);
    }
    if (strcmp(argv[1], "child") == 0) {
        const uint64_t end = (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) + 25000000U;
        if (audio_open() != -SCENE_ENODEV || sleep_until(UINT64_MAX) != -SCENE_EINVAL || sleep_until(0) ||
            sleep_until(end) ||
            (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) < end) {
            return 10;
        }
        if (errno != SCENE_EINVAL || !check_tls()) {
            return 12;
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
    if (strcmp(argv[1], "tls-guard") == 0) {
        const uintptr_t below = ((uintptr_t)seed & ~(uintptr_t)4095U) - 1U;
        return *(volatile uint8_t *)below;
    }
    if (strcmp(argv[1], "orphan") == 0) {
        if (!scene_map(65537)) {
            return 53;
        }
        while (getppid() != 0) {
            (void)scene_call(SCENE_SYS_YIELD, 0, 0, 0, 0);
        }
        if (!check_tls()) {
            return 13;
        }
        puts("Adopted user child completed");
        return 0;
    }
    const int region_status = regions();
    if (region_status) {
        return region_status;
    }
    const char *missing[] = {"/bin/missing"};
    const char *invalid[] = {(const char *)UINTPTR_MAX};
    char oversized[SCENE_ARG_LENGTH + 1U];
    memset(oversized, 'a', SCENE_ARG_LENGTH);
    oversized[SCENE_ARG_LENGTH] = 0;
    const char *large[SCENE_ARG_MAX] = {"/bin/missing"};
    for (size_t i = 1; i < SCENE_ARG_MAX; ++i) {
        large[i] = oversized;
    }
    if (spawn(2, large) != -SCENE_E2BIG) {
        return 30;
    }
    oversized[SCENE_ARG_LENGTH - 1U] = 0;
    if (spawn(SCENE_ARG_MAX, large) != -SCENE_ENOENT) {
        return 31;
    }
    large[0] = "/bin/lifecycle";
    const int64_t full = spawn(SCENE_ARG_MAX, large);
    struct scene_exit_status completed;
    if (full <= 0 || waitpid((uint64_t)full, &completed) != full ||
        completed.fault != 0 || completed.code != 0) {
        return 33;
    }
    puts("User full argument vector and length bounds: verified");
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
    if (!check_tls() || errno != SCENE_ECHILD) {
        return 14;
    }
    puts("User TLS template, zero fill, errno and peer isolation: verified");
    const int64_t guard = child("tls-guard");
    if (guard <= bad || waitpid((uint64_t)guard, &status) != guard ||
        status.fault != 15 || status.address != ((uintptr_t)seed & ~(uintptr_t)4095U) - 1U ||
        (status.error & 7U) != 4U || !check_tls()) {
        return 15;
    }
    puts("User TLS lower guard fault: verified");
    puts("User parent received child IPC and recovered fault status");
    const int64_t orphan = child("orphan");
    return orphan > 0 && scene_call(SCENE_SYS_TRY_WAIT, (uint64_t)orphan, 0, 0, 0) == 0 ? 0 : 8;
}
