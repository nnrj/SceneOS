#ifndef SCENE_AI_GATEWAY_H
#define SCENE_AI_GATEWAY_H

#include <automation.h>
#include "json.h"

enum ai_action {
    INVALID, SYSTEM_INFO, CALCULATE, PROCESS_INFO, NETWORK_INFO, STAT, AUDIT, COPY,
    WINDOW_LIST, WINDOW_OPEN, PROPOSE
};

struct ai_command {
    struct receipt *slot;
    const struct scene_request *request;
    const char *id, *first, *second;
    enum ai_action action;
    bool preview;
    bool pending;
    const char *decision;
};

void ai_dispatch(const struct scene_request *request);
bool ai_model_start(void);
bool ai_model_stop(void);
const char *ai_propose(const struct ai_command *cmd, struct json_output *out);
void ai_history(const struct scene_request *request);
const char *ai_execute(struct ai_command *cmd, struct json_output *result);
const char *ai_audit(const struct ai_command *cmd, struct json_output *result);
const char *ai_review(struct ai_command *cmd, int64_t revision, uint64_t bytes);
const char *ai_windows(struct json_output *result);
const char *ai_copy(struct ai_command *cmd, struct json_output *result,
    int64_t revision, uint64_t bytes);
uint64_t ai_poll_deadline(void);
void ai_poll(void);
void ai_finish(const struct ai_command *cmd, const char *error, const struct json_output *result);

#endif
