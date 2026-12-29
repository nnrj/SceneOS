#include "../automation/gateway.h"
#include "../automation/review.h"
#include <string.h>

int main(void) {
    const int64_t supervisor = service_pid(SCENE_SERVICE_INIT);
    if (getppid() || service_pid(SCENE_SERVICE_AUTOMATION) != getpid() || supervisor <= 0) {
        return 1;
    }
    puts(ai_model_start() ? "aid isolated intent model ready" : "aid intent model unavailable");
    puts("aid scene.ai/1 ready");
    for (;;) {
        struct scene_request r;
        ai_poll();
        const int n = request_next(&r, ai_poll_deadline());
        if (n == -SCENE_ECANCELED || n == -SCENE_EAGAIN || n == -SCENE_ETIMEDOUT) {
            continue;
        }
        if (n < 0) {
            return 2;
        }
        if (r.sender == (uint64_t)supervisor && n == 4 && !memcmp(r.bytes, "STOP", 4)) {
            if (!ai_model_stop()) {
                return 3;
            }
            (void)request_reply(r.token, "DONE", 4);
            return 0;
        }
        if (n == sizeof(struct history_request) &&
                (int64_t)r.sender == service_pid(SCENE_SERVICE_DESKTOP)) {
            ai_history(&r);
        } else {
            ai_dispatch(&r);
        }
    }
}
