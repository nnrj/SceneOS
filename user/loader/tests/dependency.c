#include <errno.h>
#include <scene.h>

static int ready;

__attribute__((constructor)) static void begin(void) {
    ready = scene_call(SCENE_SYS_LINK, SCENE_LINK_FINISH, 0, 0, 0) == -SCENE_EACCES;
    errno = 0;
    (void)write_all(1, "D", 1);
}

__attribute__((destructor)) static void end(void) {
    (void)write_all(1, "d", 1);
}

int dependency(void) {
    return ready ? 27 : -1;
}
