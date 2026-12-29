#include <errno.h>
#include <scene.h>
#include <string.h>

extern int library(int value);
extern _Thread_local volatile int shared_slot;
extern int shared_value;
extern int *const protected_slot;
static _Thread_local _Alignas(256) volatile uint64_t local = 123;
static _Thread_local volatile uint64_t empty[513];
static int initialized;
static void (*volatile run)(void);

__attribute__((constructor)) static void begin(void) {
    initialized = shared_value;
    (void)write_all(1, "P", 1);
}

__attribute__((destructor)) static void end(void) {
    (void)write_all(1, "p", 1);
}

int main(int argc, char **argv) {
    if (argc != 2 || initialized != 27 || protected_slot != &shared_value ||
        ((uintptr_t)&local & 255U) || local != 123 || empty[512] || shared_slot != 9 ||
        errno != 0 || close(-1) != -SCENE_EBADF || errno != SCENE_EBADF) {
        return 2;
    }
    empty[512] = (uint64_t)getpid();
    shared_slot = 14;
    if (library(14) != 42 || empty[512] != (uint64_t)getpid() || shared_slot != 15 ||
        errno != SCENE_EBADF || local != 123) {
        return 3;
    }
    void *page = scene_map(4096);
    if (!page || scene_call(SCENE_SYS_LINK, SCENE_LINK_EXEC, (uintptr_t)page, 4096, 0) !=
        -SCENE_EACCES || scene_unmap(page)) {
        return 4;
    }
    (void)write_all(1, "M", 1);
    if (!strcmp(argv[1], "run")) {
        return 42;
    }
    if (!strcmp(argv[1], "text")) {
        *(volatile unsigned char *)(uintptr_t)&main = 0;
    }
    if (!strcmp(argv[1], "relro")) {
        *(volatile uintptr_t *)(uintptr_t)&protected_slot = 0;
    }
    if (!strcmp(argv[1], "nx")) {
        run = (void (*)(void))(uintptr_t)&shared_value;
        run();
    }
    return 5;
}
