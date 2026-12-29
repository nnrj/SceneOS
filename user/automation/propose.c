#include "gateway.h"
#include "intent.h"
#include <string.h>

static int64_t model;

static const struct {
    const char *action, *app;
    unsigned arguments;
} proposals[INTENT_COUNT] = {
    [INTENT_SYSTEM] = {"system.info", "", 0},
    [INTENT_PROCESS] = {"process.info", "", 0},
    [INTENT_NETWORK] = {"network.info", "", 0},
    [INTENT_WINDOWS] = {"window.list", "", 0},
    [INTENT_CALC] = {"system.calculate", "", 1},
    [INTENT_STAT] = {"fs.stat", "", 1},
    [INTENT_COPY] = {"fs.copy", "", 2},
    [INTENT_CALCULATOR] = {"window.open", "Calculator", 0},
    [INTENT_FILES] = {"window.open", "Files", 0},
    [INTENT_COUNTER] = {"window.open", "Counter", 0},
};

static uint64_t deadline(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) + UINT64_C(1000000000);
}

static int query(uint32_t operation, const char *text, uint64_t until, struct prediction *result) {
    if (model <= 0) {
        return -SCENE_ENODEV;
    }
    struct intent_query q = {.operation = operation};
    memcpy(q.text, text, strlen(text) + 1);
    struct scene_request r = {.size = sizeof(q)};
    memcpy(r.bytes, &q, sizeof(q));
    const int n = request_call((uint64_t)model, &r, until);
    if (n < 0) {
        return n;
    }
    if (r.sender != (uint64_t)model) {
        return -SCENE_EIO;
    }
    if (operation == INTENT_STOP) {
        return n == 4 && !memcmp(r.bytes, "DONE", 4) ? 0 : -SCENE_EIO;
    }
    if (n != sizeof(*result)) {
        return -SCENE_EIO;
    }
    memcpy(result, r.bytes, sizeof(*result));
    return 0;
}

bool ai_model_start(void) {
    const char *args[] = {"/bin/intent"};
    model = spawn(1, args);
    struct prediction result;
    return query(INTENT_PREDICT, "", deadline(), &result) == 0 && !result.label;
}

bool ai_model_stop(void) {
    if (model <= 0) {
        return true;
    }
    struct scene_exit_status status;
    return query(INTENT_STOP, "", deadline(), 0) == 0 &&
        waitpid((uint64_t)model, &status) == model && !status.fault && !status.code;
}

const char *ai_propose(const struct ai_command *cmd, struct json_output *out) {
    if (strlen(cmd->first) > INTENT_TEXT) {
        return "invalid_arguments";
    }
    const uint64_t limit = deadline();
    const uint64_t until = cmd->request->deadline < limit ? cmd->request->deadline : limit;
    struct prediction p;
    const int error = query(INTENT_PREDICT, cmd->first, until, &p);
    if (error) {
        return error == -SCENE_ETIMEDOUT ? "timeout" : "unavailable";
    }
    /* The responder has no strings, arguments, options or credentials in
     * its reply. Only these finite labels can reach the public proposal. */
    if (!p.label || p.label >= INTENT_COUNT || p.score > 1000 || p.margin > p.score ||
            p.score < 470 || p.margin < 110) {
        return "unknown_intent";
    }
    json_raw(out, "{\"action\":");
    json_quote(out, proposals[p.label].action);
    json_raw(out, ",\"app\":");
    json_quote(out, proposals[p.label].app);
    json_raw(out, ",\"operands\":");
    json_number(out, proposals[p.label].arguments);
    json_raw(out, ",\"score\":");
    json_number(out, p.score);
    json_raw(out, ",\"margin\":");
    json_number(out, p.margin);
    json_raw(out, "}");
    return 0;
}
