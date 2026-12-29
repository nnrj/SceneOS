#include "../automation/intent.h"
#include <string.h>

struct vector {
    const char *text;
    uint32_t label, score, margin;
};

static const struct vector vectors[] = {
#include "intent_vectors.h"
};

static uint64_t deadline(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) + UINT64_C(2000000000);
}

int intent_test(void) {
    const char *args[] = {"/bin/./intent", "verify"};
    if (spawn_io(2, args, 0, 1) != -SCENE_EACCES) {
        return 1;
    }
    const int64_t model = spawn(2, args);
    if (model <= 0) {
        return 2;
    }
    for (unsigned i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
        const struct vector *v = &vectors[i];
        struct intent_query q = {.operation = INTENT_PREDICT};
        memcpy(q.text, v->text, strlen(v->text) + 1);
        struct scene_request r = {.size = sizeof(q)};
        memcpy(r.bytes, &q, sizeof(q));
        struct prediction p;
        if (request_call((uint64_t)model, &r, deadline()) != sizeof(p) ||
                r.sender != (uint64_t)model) {
            return 3;
        }
        memcpy(&p, r.bytes, sizeof(p));
        if (p.label != v->label || p.score != v->score || p.margin != v->margin) {
            return 10 + (int)i;
        }
    }
    const struct intent_query stop = {.operation = INTENT_STOP};
    struct scene_request r = {.size = sizeof(stop)};
    memcpy(r.bytes, &stop, sizeof(stop));
    struct scene_exit_status status;
    return request_call((uint64_t)model, &r, deadline()) == 4 && !memcmp(r.bytes, "DONE", 4) &&
        waitpid((uint64_t)model, &status) == model && !status.fault && !status.code ? 0 : 4;
}
