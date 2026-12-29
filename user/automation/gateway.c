#include "gateway.h"
#include "intent.h"
#include "review.h"
#include <string.h>

static const struct {
    const char *name, *capability, *first, *second;
} policies[] = {
    [INVALID] = {"unknown", "none", 0, 0},
    [SYSTEM_INFO] = {"system.info", "system.read", 0, 0},
    [CALCULATE] = {"system.calculate", "math.evaluate", "expression", 0},
    [PROCESS_INFO] = {"process.info", "process.self", 0, 0},
    [NETWORK_INFO] = {"network.info", "network.status", 0, 0},
    [STAT] = {"fs.stat", "fs.metadata", "path", 0},
    [AUDIT] = {"system.audit", "audit.self", "id", 0},
    [COPY] = {"fs.copy", "fs.create", "source", "destination"},
    [WINDOW_LIST] = {"window.list", "window.read", 0, 0},
    [WINDOW_OPEN] = {"window.open", "window.launch", "app", 0},
    [PROPOSE] = {"system.propose", "intent.classify", "text", 0},
};

#define AUDIT_COUNT 128U
#define RECEIPTS 48U

struct event {
    uint64_t sequence, time, pid;
    char id[AI_ID_CAP], first[AI_PATH_CAP], second[AI_PATH_CAP];
    enum ai_action action;
    const char *decision, *error;
    bool preview, delivered;
};

static struct event events[AUDIT_COUNT];
static uint64_t sequence;

/* A successful mutation is never evicted while the original process can
 * retry. If all slots are pinned, fail closed before asking for approval. */
struct receipt {
    uint64_t pid, serial;
    char id[AI_ID_CAP];
    bool pinned, awaiting;
    uint32_t size;
    uint8_t bytes[SCENE_REQUEST_MAX];
    struct json_output reply;
    const char *error;
};

static struct receipt receipts[RECEIPTS];

static bool identifier(const char *s) {
    if (!s || !*s || strlen(s) >= AI_ID_CAP) {
        return false;
    }
    while (*s) {
        if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') ||
            (*s >= '0' && *s <= '9') || *s == '-' || *s == '_')) {
            return false;
        }
        ++s;
    }
    return true;
}

static const char *decode(struct json_doc *doc, struct ai_command *cmd) {
    const struct scene_request *r = cmd->request;
    if (!json_parse(doc, r->bytes, r->size)) {
        return "invalid_json";
    }
    const char *id = json_string(doc, 0, "request_id");
    if (!identifier(id)) {
        return "invalid_id";
    }
    cmd->id = id;
    const char *version = json_string(doc, 0, "protocol");
    if (!version || strcmp(version, AI_PROTOCOL)) {
        return "unsupported_protocol";
    }
    const char *name = json_string(doc, 0, "action");
    for (unsigned i = 1; name && i < sizeof(policies) / sizeof(policies[0]); ++i) {
        if (!strcmp(name, policies[i].name)) {
            cmd->action = (enum ai_action)i;
            break;
        }
    }
    if (!cmd->action) {
        return "unknown_action";
    }
    struct json_field *args = json_take(doc, 0, "arguments");
    if (!args || args->type != JSON_OBJECT) {
        return "invalid_arguments";
    }
    const unsigned index = (unsigned)(args - doc->fields);
    const char *key = policies[cmd->action].first;
    const char *other = policies[cmd->action].second;
    if (key) {
        cmd->first = json_string(doc, index, key);
        if (!cmd->first || !*cmd->first) {
            return "invalid_arguments";
        }
    }
    if (other) {
        cmd->second = json_string(doc, index, other);
        if (!cmd->second || !*cmd->second) {
            return "invalid_arguments";
        }
    }
    if ((cmd->action == AUDIT && !identifier(cmd->first)) ||
            (cmd->action == PROPOSE && strlen(cmd->first) > INTENT_TEXT)) {
        return "invalid_arguments";
    }
    struct json_field *options = json_take(doc, 0, "options");
    if (options) {
        if (options->type != JSON_OBJECT || (cmd->action != COPY && cmd->action != WINDOW_OPEN)) {
            return "invalid_options";
        }
        const unsigned parent = (unsigned)(options - doc->fields);
        struct json_field *dry = json_take(doc, parent, "dry_run");
        struct json_field *overwrite = json_take(doc, parent, "overwrite");
        if ((dry && dry->type != JSON_BOOL) ||
            (overwrite && (cmd->action != COPY || overwrite->type != JSON_BOOL))) {
            return "invalid_options";
        }
        if (overwrite && overwrite->number) {
            return "overwrite_forbidden";
        }
        cmd->preview = dry && dry->number;
    }
    return json_consumed(doc) ? 0 : "unknown_field";
}

static void record(const struct ai_command *cmd, const char *error, bool delivered) {
    struct event *e = &events[sequence % AUDIT_COUNT];
    *e = (struct event){
        .sequence = ++sequence, .pid = cmd->request->sender, .action = cmd->action,
        .time = (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0),
        .decision = cmd->decision, .preview = cmd->preview, .error = error, .delivered = delivered,
    };
    memcpy(e->id, cmd->id, strlen(cmd->id) + 1);
    if (cmd->action == STAT || cmd->action == COPY || cmd->action == WINDOW_OPEN) {
        if (cmd->first && strlen(cmd->first) < sizeof(e->first)) {
            memcpy(e->first, cmd->first, strlen(cmd->first) + 1);
        }
        if (cmd->second && strlen(cmd->second) < sizeof(e->second)) {
            memcpy(e->second, cmd->second, strlen(cmd->second) + 1);
        }
    }
}

static void visible(char *out, size_t cap, const char *s) {
    size_t i = 0;
    while (s[i] && i + 1 < cap) {
        out[i] = s[i] >= ' ' && s[i] <= '~' ? s[i] : '?';
        ++i;
    }
    out[i] = 0;
}

void ai_history(const struct scene_request *request) {
    struct history_request query;
    memcpy(&query, request->bytes, sizeof(query));
    struct history_reply reply = {
        .oldest = sequence > AUDIT_COUNT ? sequence - AUDIT_COUNT + 1 : 1,
        .newest = sequence,
    };
    if (sequence) {
        const uint64_t wanted = !query.sequence || query.sequence > sequence ? sequence :
            query.sequence < reply.oldest ? reply.oldest : query.sequence;
        const struct event *e = &events[(wanted - 1) % AUDIT_COUNT];
        reply.sequence = e->sequence;
        reply.time = e->time;
        reply.pid = e->pid;
        reply.preview = e->preview;
        reply.delivered = e->delivered;
        visible(reply.id, sizeof(reply.id), e->id);
        visible(reply.first, sizeof(reply.first), e->first);
        visible(reply.second, sizeof(reply.second), e->second);
        visible(reply.action, sizeof(reply.action), policies[e->action].name);
        visible(reply.capability, sizeof(reply.capability), policies[e->action].capability);
        visible(reply.decision, sizeof(reply.decision), e->decision);
        visible(reply.outcome, sizeof(reply.outcome), e->error ? e->error : "ok");
    }
    (void)request_reply(request->token, &reply, sizeof(reply));
}

const char *ai_audit(const struct ai_command *cmd, struct json_output *result) {
    for (unsigned i = 0; i < AUDIT_COUNT && i < sequence; ++i) {
        const struct event *e = &events[(sequence - i - 1) % AUDIT_COUNT];
        if (e->pid != cmd->request->sender || strcmp(e->id, cmd->first)) {
            continue;
        }
        json_raw(result, "{\"sequence\":");
        json_number(result, e->sequence);
        json_raw(result, ",\"time_ns\":");
        json_number(result, e->time);
        json_raw(result, ",\"pid\":");
        json_number(result, e->pid);
        json_raw(result, ",\"id\":");
        json_quote(result, e->id);
        json_raw(result, ",\"action\":");
        json_quote(result, policies[e->action].name);
        json_raw(result, ",\"capability\":");
        json_quote(result, policies[e->action].capability);
        json_raw(result, ",\"resource\":");
        json_quote(result, e->first);
        json_raw(result, ",\"destination\":");
        json_quote(result, e->second);
        json_raw(result, ",\"decision\":");
        json_quote(result, e->decision);
        json_raw(result, ",\"outcome\":");
        json_quote(result, e->error ? e->error : "ok");
        json_raw(result, e->preview ? ",\"dry_run\":true" : ",\"dry_run\":false");
        json_raw(result, e->delivered ? ",\"delivered\":true}" : ",\"delivered\":false}");
        return 0;
    }
    return "not_found";
}

static struct receipt *reserve(const struct ai_command *cmd) {
    struct receipt *oldest = 0;
    unsigned retained = 0;
    for (unsigned i = 0; i < RECEIPTS; ++i) {
        struct receipt *slot = &receipts[i];
        if (slot->pid == cmd->request->sender && !strcmp(slot->id, cmd->id)) {
            return slot;
        }
        if (slot->awaiting) {
            continue;
        }
        if (slot->pinned && scene_call(SCENE_SYS_REQUEST, SCENE_REQUEST_ALIVE, slot->pid, 0, 0) == 0) {
            slot->pinned = false;
        }
        if (slot->pinned && slot->pid == cmd->request->sender) {
            ++retained;
        }
        if (!slot->pinned && (!oldest || slot->serial < oldest->serial)) {
            oldest = slot;
        }
    }
    /* A single long-running client cannot exhaust the global table. */
    return retained >= 16 && !cmd->preview && (cmd->action == COPY || cmd->action == WINDOW_OPEN)
        ? 0 : oldest;
}

static void send_result(const struct ai_command *cmd, const char *error, const struct json_output *out) {
    const int n = request_reply(cmd->request->token, out->text, out->length);
    record(cmd, error, n == (int)out->length);
}

void ai_dispatch(const struct scene_request *request) {
    struct json_doc doc;
    struct ai_command cmd = {.request = request, .id = "", .decision = "reject"};
    const char *error = decode(&doc, &cmd);
    struct receipt *slot = error ? 0 : reserve(&cmd);
    if (slot && slot->pid == request->sender && !strcmp(slot->id, cmd.id)) {
        if (slot->awaiting) {
            error = "busy";
        } else if (slot->size == request->size && !memcmp(slot->bytes, request->bytes, slot->size)) {
            cmd.decision = "replay";
            send_result(&cmd, slot->error, &slot->reply);
            return;
        } else {
            error = "id_conflict";
        }
        slot = 0;
    }
    cmd.slot = slot;
    struct json_output result = {0};
    if (!error) {
        if (!slot) {
            error = "receipts_full";
        } else if (request_peer(request->token) != (int64_t)request->sender) {
            error = "cancelled";
        } else {
            error = ai_execute(&cmd, &result);
            if (cmd.pending) {
                slot->pid = request->sender;
                slot->awaiting = true;
                memcpy(slot->id, cmd.id, strlen(cmd.id) + 1);
                return;
            }
        }
    }
    ai_finish(&cmd, error, &result);
}

void ai_finish(const struct ai_command *cmd, const char *error, const struct json_output *result) {
    struct receipt *slot = cmd->slot;
    const struct scene_request *request = cmd->request;
    struct json_output out = {0};
    json_raw(&out, "{\"protocol\":\"" AI_PROTOCOL "\",\"request_id\":");
    json_quote(&out, cmd->id);
    if (result->failed || result->length > SCENE_REQUEST_MAX - 128U) {
        error = "result_too_large";
    }
    if (error) {
        json_raw(&out, ",\"ok\":false,\"error\":");
        json_quote(&out, error);
    } else {
        json_raw(&out, ",\"ok\":true,\"result\":");
        json_raw(&out, result->text);
    }
    json_raw(&out, "}");
    if (slot) {
        slot->pid = request->sender;
        slot->serial = sequence + 1;
        slot->awaiting = false;
        memcpy(slot->id, cmd->id, strlen(cmd->id) + 1);
        slot->size = request->size;
        memcpy(slot->bytes, request->bytes, request->size);
        slot->reply = out;
        slot->error = error;
        slot->pinned = (cmd->action == COPY || cmd->action == WINDOW_OPEN) && !cmd->preview &&
            (!error || !strcmp(error, "outcome_unknown"));
    }
    send_result(cmd, error, &out);
}
