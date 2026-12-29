#include "gateway.h"
#include "review.h"
#include <string.h>

#define POLL_PERIOD UINT64_C(50000000)
#define REVIEW_LIMIT UINT64_C(30000000000)

/* Keep the client blocked on its own token. The gateway only waits for
 * short frame-loop RPCs, so other readers can run during human review. */
static struct {
    struct ai_command cmd;
    struct scene_request request;
    struct review_message message;
    int64_t revision;
    uint64_t next;
} pending;

static uint64_t now(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
}

static int desktop(const struct review_message *message, uint32_t op, struct review_reply *reply) {
    const int64_t pid = service_pid(SCENE_SERVICE_DESKTOP);
    if (pid <= 0) {
        return -SCENE_ENODEV;
    }
    struct review_message m = *message;
    m.operation = op;
    uint64_t until = now() + UINT64_C(500000000);
    if (op != REVIEW_CANCEL && m.deadline && m.deadline < until) {
        until = m.deadline;
    }
    struct scene_request r = {.size = sizeof(m)};
    memcpy(r.bytes, &m, sizeof(m));
    const int n = request_call((uint64_t)pid, &r, until);
    if (n < 0) {
        return n;
    }
    if (n != sizeof(*reply) || r.sender != (uint64_t)pid) {
        return -SCENE_EIO;
    }
    memcpy(reply, r.bytes, sizeof(*reply));
    return 0;
}

const char *ai_windows(struct json_output *result) {
    struct review_reply reply;
    if (desktop(&(struct review_message){0}, REVIEW_LIST, &reply) || reply.status != REVIEW_COUNTS) {
        return "unavailable";
    }
    json_raw(result, "{\"visible\":");
    json_number(result, reply.visible);
    json_raw(result, ",\"minimized\":");
    json_number(result, reply.minimized);
    json_raw(result, "}");
    return 0;
}

const char *ai_review(struct ai_command *cmd, int64_t revision, uint64_t bytes) {
    if (pending.cmd.request) {
        return "busy";
    }
    const struct scene_request *r = cmd->request;
    const uint64_t limit = now() + REVIEW_LIMIT;
    struct review_message *m = &pending.message;
    *m = (struct review_message){
        .ticket = r->token, .caller = r->sender, .bytes = bytes,
        .deadline = r->deadline < limit ? r->deadline : limit,
    };
    memcpy(m->id, cmd->id, strlen(cmd->id) + 1);
    memcpy(m->first, cmd->first, strlen(cmd->first) + 1);
    if (cmd->second) {
        memcpy(m->second, cmd->second, strlen(cmd->second) + 1);
    }
    struct review_reply reply;
    const uint32_t op = cmd->action == COPY ? REVIEW_SHOW_COPY : REVIEW_SHOW_OPEN;
    const int error = desktop(m, op, &reply);
    if (error) {
        if (error == -SCENE_ETIMEDOUT) {
            (void)desktop(m, REVIEW_CANCEL, &reply);
        }
        return "confirmation_unavailable";
    }
    if (reply.status != REVIEW_PENDING) {
        return "busy";
    }
    cmd->pending = true;
    pending.request = *r;
    pending.cmd = *cmd;
    pending.cmd.request = &pending.request;
    pending.cmd.id = m->id;
    pending.cmd.first = m->first;
    pending.cmd.second = cmd->second ? m->second : 0;
    pending.revision = revision;
    pending.next = now() + POLL_PERIOD;
    return 0;
}

uint64_t ai_poll_deadline(void) {
    if (!pending.cmd.request) {
        return UINT64_MAX;
    }
    return pending.next < pending.message.deadline ? pending.next : pending.message.deadline;
}

static const char *start_window(struct json_output *out) {
    struct review_reply reply;
    const int error = desktop(&pending.message, REVIEW_START, &reply);
    if (error) {
        return "outcome_unknown";
    }
    if (reply.status != REVIEW_STARTED || !reply.pid) {
        return "launch_failed";
    }
    json_raw(out, "{\"started\":true,\"confirmation_required\":true,\"pid\":");
    json_number(out, reply.pid);
    json_raw(out, "}");
    return 0;
}

void ai_poll(void) {
    struct ai_command *cmd = &pending.cmd;
    const struct review_message *m = &pending.message;
    if (!cmd->request || now() < ai_poll_deadline()) {
        return;
    }
    struct review_reply reply;
    struct json_output out = {0};
    const char *error = 0;
    cmd->decision = "reject";
    if (now() >= m->deadline || request_peer(m->ticket) != (int64_t)m->caller) {
        error = "timeout";
    } else if (desktop(m, REVIEW_POLL, &reply)) {
        error = now() >= m->deadline ? "timeout" : "confirmation_unavailable";
    } else if (reply.status == REVIEW_PENDING) {
        pending.next = now() + POLL_PERIOD;
        return;
    } else if (reply.status == REVIEW_DENIED) {
        cmd->decision = "denied";
        error = "denied";
    } else if (reply.status != REVIEW_APPROVED || now() >= m->deadline ||
            request_peer(m->ticket) != (int64_t)m->caller) {
        error = "timeout";
    } else {
        cmd->decision = "approved";
        error = cmd->action == COPY ? ai_copy(cmd, &out, pending.revision, m->bytes) : start_window(&out);
    }
    if (error) {
        (void)desktop(m, REVIEW_CANCEL, &reply);
    }
    ai_finish(cmd, error, &out);
    pending.cmd.request = 0;
}
