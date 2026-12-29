#include "gateway.h"
#include <arithmetic.h>
#include <copy.h>
#include <net.h>
#include <string.h>

static const char *status(int code) {
    switch (code) {
        case -SCENE_ENOENT: return "not_found";
        case -SCENE_EEXIST: return "already_exists";
        case -SCENE_ENOTDIR: return "not_directory";
        case -SCENE_EISDIR: return "not_file";
        case -SCENE_ENODEV: return "unavailable";
        case -SCENE_EAGAIN: return "changed";
        case -SCENE_ETIMEDOUT: return "timeout";
        case -SCENE_ECANCELED: return "cancelled";
        case -SCENE_EBUSY: return "busy";
        case -SCENE_ENOSPC: return "no_space";
        default: return "io_error";
    }
}

static bool reserved(const char *path) {
    char name[10];
    if (strlen(path) != sizeof(name) - 1) {
        return false;
    }
    for (size_t i = 0; i < sizeof(name); ++i) {
        const char c = path[i];
        name[i] = c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
    }
    return !strcmp(name, "SCENE.CFG") || !strcmp(name, "SCENE.TMP");
}

/* Literal, visible ASCII file components that fit the approval surface in
 * full. Exclude hidden names, FAT short aliases (~) and ambiguous endings. */
static bool allowed_path(const char *path, bool write_access) {
    const size_t length = strlen(path);
    if (length >= AI_PATH_CAP) {
        return false;
    }
    if (length > 6 && !memcmp(path, "/data/", 6)) {
        path += 6;
        if (reserved(path)) {
            return false;
        }
    } else if (!write_access && length > 7 && !memcmp(path, "/share/", 7)) {
        path += 7;
    } else {
        return false;
    }
    const char *part = path;
    for (;; ++path) {
        const char c = *path;
        if (c == '/' || !c) {
            if (part == path || *part == '.' || path[-1] == '.') {
                return false;
            }
            if (!c) {
                return true;
            }
            part = path + 1;
        } else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                     (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
            return false;
        }
    }
}

static const char *file_action(struct ai_command *cmd, struct json_output *out) {
    if (!allowed_path(cmd->first, false) || (cmd->second && !allowed_path(cmd->second, true))) {
        return "scope_denied";
    }
    const int64_t revision = fs_revision();
    struct scene_stat source;
    int error = stat(cmd->first, &source);
    if (error) {
        return status(error);
    }
    if (cmd->action == STAT) {
        cmd->decision = "allow";
        json_raw(out, "{\"type\":");
        json_quote(out, source.type == SCENE_FILE_REGULAR ? "file" : "directory");
        json_raw(out, ",\"bytes\":");
        json_number(out, source.size);
        json_raw(out, "}");
        return 0;
    }
    if (source.type != SCENE_FILE_REGULAR) {
        return "not_file";
    }
    char parent[AI_PATH_CAP];
    size_t n = strlen(cmd->second);
    while (n && cmd->second[n - 1] != '/') {
        --n;
    }
    memcpy(parent, cmd->second, n - 1);
    parent[n - 1] = 0;
    struct scene_stat destination;
    error = stat(parent, &destination);
    if (error || destination.type != SCENE_FILE_DIRECTORY) {
        return status(error ? error : -SCENE_ENOTDIR);
    }
    error = stat(cmd->second, &destination);
    if (error != -SCENE_ENOENT) {
        return status(error ? error : -SCENE_EEXIST);
    }
    if (revision <= 0 || fs_revision() != revision) {
        return "changed";
    }
    if (!cmd->preview) {
        return ai_review(cmd, revision, source.size);
    }
    cmd->decision = "preview";
    json_raw(out, "{\"created\":false,\"confirmation_required\":true,\"bytes\":");
    json_number(out, source.size);
    json_raw(out, "}");
    return 0;
}

static const struct scene_request *copy_request;

static int active(uint64_t done) {
    (void)done;
    return request_peer(copy_request->token) == (int64_t)copy_request->sender;
}

const char *ai_copy(struct ai_command *cmd, struct json_output *out,
        int64_t revision, uint64_t bytes) {
    copy_request = cmd->request;
    const int error = copy_file(cmd->first, cmd->second, revision, active);
    copy_request = 0;
    if (error) {
        return status(error);
    }
    json_raw(out, "{\"created\":true,\"confirmation_required\":true,\"bytes\":");
    json_number(out, bytes);
    json_raw(out, "}");
    return 0;
}

const char *ai_execute(struct ai_command *cmd, struct json_output *out) {
    if (cmd->action == STAT || cmd->action == COPY) {
        return file_action(cmd, out);
    }
    if (cmd->action == WINDOW_OPEN) {
        if (strcmp(cmd->first, "Calculator") && strcmp(cmd->first, "Files") &&
            strcmp(cmd->first, "Counter")) {
            return "scope_denied";
        }
        if (!cmd->preview) {
            return ai_review(cmd, 0, 0);
        }
        cmd->decision = "preview";
        json_raw(out, "{\"started\":false,\"confirmation_required\":true}");
        return 0;
    }
    cmd->decision = "allow";
    switch (cmd->action) {
        case PROPOSE:
            return ai_propose(cmd, out);
        case WINDOW_LIST:
            return ai_windows(out);
        case SYSTEM_INFO:
            json_raw(out, "{\"uptime_ns\":");
            json_number(out, (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0));
            json_raw(out, ",\"cpu_mask\":");
            json_number(out, (uint32_t)scene_cpu_available());
            break;
        case PROCESS_INFO: {
            const int64_t parent = request_parent(cmd->request->token);
            if (parent < 0) {
                return "cancelled";
            }
            json_raw(out, "{\"pid\":");
            json_number(out, cmd->request->sender);
            json_raw(out, ",\"parent\":");
            json_number(out, (uint64_t)parent);
            break;
        }
        case NETWORK_INFO: {
            struct net_info info;
            const int error = net_info(&info);
            if (error) {
                return status(error);
            }
            json_raw(out, info.nic.link ? "{\"link\":true" : "{\"link\":false");
            json_raw(out, info.address ? ",\"configured\":true" : ",\"configured\":false");
            break;
        }
        case CALCULATE: {
            char value[RESULT_CAP];
            if (!calculate(cmd->first, value)) {
                return "invalid_expression";
            }
            json_raw(out, "{\"value\":");
            json_quote(out, value);
            break;
        }
        case AUDIT:
            return ai_audit(cmd, out);
        default:
            return "unknown_action";
    }
    json_raw(out, "}");
    return 0;
}
