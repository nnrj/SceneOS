#include <scene.h>

extern int dependency(void);
_Thread_local _Alignas(128) volatile int shared_slot = 9;
static _Thread_local volatile unsigned char buffer[4112];
int shared_value;
int *const protected_slot = &shared_value;

__attribute__((constructor)) static void begin(void) {
    shared_value = dependency();
    (void)write_all(1, "L", 1);
}

__attribute__((destructor)) static void end(void) {
    (void)write_all(1, "l", 1);
}

int library(int value) {
    if (shared_slot != value || ((uintptr_t)&shared_slot & 127U) ||
        buffer[4111] || buffer[0] || shared_value != 27) {
        return -1;
    }
    buffer[4111] = (unsigned char)getpid();
    ++shared_slot;
    (void)scene_call(SCENE_SYS_YIELD, 0, 0, 0, 0);
    return buffer[4111] == (unsigned char)getpid() ? shared_value + shared_slot : -1;
}
