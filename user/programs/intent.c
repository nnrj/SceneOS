#include "../automation/intent.h"
#include <string.h>

/* This responder has no service registration, no filesystem access and
 * no right to open an outbound channel. It accepts only its parent's RPC. */
int main(int argc, char **argv) {
    const int64_t parent = getppid();
    if (parent <= 0) {
        return 1;
    }
#if defined(SCENEOS_SHELL_SELF_TEST)
    if (argc == 2 && !strcmp(argv[1], "verify")) {
        struct scene_request r = {.size = 1};
        const char *args[] = {"/bin/echo"};
        if (open("/share/offsets.bin", 0) != -SCENE_EACCES ||
            write(1, "x", 1) != -SCENE_EACCES || read(0, r.bytes, 1) != -SCENE_EACCES ||
            service_pid(SCENE_SERVICE_AUTOMATION) != -SCENE_EACCES ||
            scene_call(SCENE_SYS_INPUT_RAW, 0, 0, 0, 0) != -SCENE_EACCES ||
            scene_call(SCENE_SYS_DISPLAY, 0, 0, 0, 0) != -SCENE_EACCES ||
            scene_call(SCENE_SYS_FS_GUARDED, 0, 0, 0, 0) != -SCENE_EACCES ||
            scene_call(SCENE_SYS_NIC, 0, 0, 0, 0) != -SCENE_EACCES ||
            scene_call(SCENE_SYS_ALLOW_SENDER, (uint64_t)parent, 1, 0, 0) != -SCENE_EACCES ||
            scene_call(SCENE_SYS_MAP_ANON, 4096, 0, 0, 0) != -SCENE_EACCES ||
            spawn(1, args) != -SCENE_EACCES || scene_set_affinity(1) != -SCENE_EACCES ||
            request_call((uint64_t)parent, &r, 0) != -SCENE_EACCES ||
            send_message((uint64_t)parent, "x", 1, 0) != -SCENE_EACCES) {
            return 3;
        }
    } else
#endif
    if (argc != 1 || strcmp(argv[0], "/bin/intent")) {
        return 4;
    }
    for (;;) {
        const uint64_t now = (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
        struct scene_request r;
        const int n = request_next(&r, now + UINT64_C(5000000000));
        if (getppid() != parent) {
            return 0;
        }
        if (n == -SCENE_ETIMEDOUT || n == -SCENE_ECANCELED) {
            continue;
        }
        if (n < 0) {
            return 2;
        }
        struct prediction reply = {0};
        if (n == sizeof(struct intent_query) && r.sender == (uint64_t)parent) {
            struct intent_query q;
            memcpy(&q, r.bytes, sizeof(q));
            if (q.operation == INTENT_STOP) {
                (void)request_reply(r.token, "DONE", 4);
                return 0;
            }
            if (q.operation == INTENT_PREDICT && !q.text[INTENT_TEXT]) {
                reply = classify(q.text);
            }
        }
        (void)request_reply(r.token, &reply, sizeof(reply));
    }
}
