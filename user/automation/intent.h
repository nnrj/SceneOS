#ifndef SCENE_INTENT_H
#define SCENE_INTENT_H

#include <scene.h>

#define INTENT_TEXT 256U
enum intent {
    INTENT_REJECT, INTENT_SYSTEM, INTENT_PROCESS, INTENT_NETWORK, INTENT_WINDOWS, INTENT_CALC,
    INTENT_STAT, INTENT_COPY, INTENT_CALCULATOR, INTENT_FILES, INTENT_COUNTER, INTENT_COUNT
};

enum intent_operation { INTENT_PREDICT = 1, INTENT_STOP };
struct intent_query {
    uint32_t operation;
    char text[INTENT_TEXT + 1];
};

struct prediction {
    uint32_t label, score, margin;
};

struct prediction classify(const char *text);

#endif
