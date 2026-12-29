#ifndef SCENE_AI_REVIEW_H
#define SCENE_AI_REVIEW_H

#include <automation.h>

/* Private service-to-service protocol. The kernel supplies both endpoints.
 * A ticket is the original live request token, never chosen by the client. */
enum review_operation { REVIEW_SHOW_COPY = 1, REVIEW_SHOW_OPEN, REVIEW_POLL,
    REVIEW_START, REVIEW_CANCEL, REVIEW_LIST };
enum review_status { REVIEW_PENDING = 1, REVIEW_APPROVED, REVIEW_DENIED, REVIEW_EXPIRED,
    REVIEW_BUSY, REVIEW_STARTED, REVIEW_COUNTS };

struct review_message {
    uint64_t ticket, caller, deadline, bytes;
    uint32_t operation, reserved;
    char id[AI_ID_CAP], first[AI_PATH_CAP], second[AI_PATH_CAP];
};

struct review_reply {
    uint64_t pid;
    uint32_t status, visible, minimized;
};

/* Private read-only history. Zero asks for the latest retained event. */
struct history_request {
    uint64_t sequence;
};

struct history_reply {
    uint64_t sequence, oldest, newest, time, pid;
    char id[AI_ID_CAP], first[AI_PATH_CAP], second[AI_PATH_CAP];
    char action[24], capability[24], decision[16], outcome[32];
    uint32_t preview, delivered;
};

#endif
