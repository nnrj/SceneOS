#include <automation.h>
#include <string.h>
#include "../automation/json.h"

static unsigned timeout = 35;

static bool input(struct json_output *out) {
    while (out->length < sizeof(out->text)) {
        const int64_t n = read(0, out->text + out->length, sizeof(out->text) - out->length);
        if (n <= 0) {
            return n == 0 && out->length > 0;
        }
        out->length += (size_t)n;
    }
    return false;
}

static bool build(int argc, const char *const *argv, struct json_output *out) {
    const char *action;
    const char *key = 0;
    bool preview = false;
    if (argc == 2 && !strcmp(argv[1], "request")) {
        return input(out);
    } else if (argc == 2 && !strcmp(argv[1], "info")) {
        action = "system.info";
    } else if (argc == 2 && !strcmp(argv[1], "self")) {
        action = "process.info";
    } else if (argc == 2 && !strcmp(argv[1], "net")) {
        action = "network.info";
    } else if (argc == 2 && !strcmp(argv[1], "windows")) {
        action = "window.list";
    } else if (argc == 3 && (!strcmp(argv[1], "ask") || !strcmp(argv[1], "suggest"))) {
        action = "system.propose";
        key = "text";
    } else if (argc == 3 && !strcmp(argv[1], "open")) {
        action = "window.open";
        key = "app";
    } else if (argc == 3 && !strcmp(argv[1], "calc")) {
        action = "system.calculate";
        key = "expression";
    } else if (argc == 3 && !strcmp(argv[1], "stat")) {
        action = "fs.stat";
        key = "path";
    } else if (argc == 4 && (!strcmp(argv[1], "preview") || !strcmp(argv[1], "copy"))) {
        action = "fs.copy";
        key = "source";
        preview = !strcmp(argv[1], "preview");
    } else {
        return false;
    }
    json_raw(out, "{\"protocol\":\"" AI_PROTOCOL "\",\"request_id\":");
    json_quote(out, !strcmp(argv[1], "ask") ? "proposal" : "cli");
    json_raw(out, ",\"action\":");
    json_quote(out, action);
    json_raw(out, ",\"arguments\":{");
    if (key) {
        json_quote(out, key);
        json_raw(out, ":");
        json_quote(out, argv[2]);
    }
    if (argc == 4 && !strcmp(action, "fs.copy")) {
        json_raw(out, ",\"destination\":");
        json_quote(out, argv[3]);
    }
    if (preview) {
        json_raw(out, "},\"options\":{\"dry_run\":true");
    }
    json_raw(out, "}}");
    return !out->failed;
}

static uint64_t deadline;

static int submit(const char *data, size_t length, struct json_doc *proposal) {
    char reply[SCENE_REQUEST_MAX + 1];
    const int n = ai_request(data, length, reply, deadline);
    struct json_doc local;
    struct json_doc *doc = proposal ? proposal : &local;
    if (n <= 0 || !json_parse(doc, (const uint8_t *)reply, (size_t)n)) {
        puts(n == -SCENE_ETIMEDOUT ? "ai: request timed out" : "ai: service error");
        return 2;
    }
    const struct json_field *ok = json_take(doc, 0, "ok");
    const bool success = ok && ok->type == JSON_BOOL && ok->number;
    if (success && proposal) {
        return 0;
    }
    puts(reply);
    return success ? 0 : 1;
}

/* The model sees only the phrase. Operands come from explicit argv slots.
 * Rebuild an ordinary request locally so every action re-enters policy. */
static bool follow(struct json_doc *doc, int argc, char **argv, struct json_output *out) {
    const struct json_field *result = json_take(doc, 0, "result");
    if (!result || result->type != JSON_OBJECT) {
        return false;
    }
    const unsigned index = (unsigned)(result - doc->fields);
    const char *action = json_string(doc, index, "action");
    const char *app = json_string(doc, index, "app");
    const struct json_field *operands = json_take(doc, index, "operands");
    if (!action || !app || !operands || operands->type != JSON_UINT ||
        operands->number != (unsigned)(argc - 3)) {
        return false;
    }
    static const struct {
        const char *action, *verb;
        int count;
    } commands[] = {
        {"system.info", "info", 0}, {"process.info", "self", 0},
        {"network.info", "net", 0}, {"window.list", "windows", 0},
        {"system.calculate", "calc", 1}, {"fs.stat", "stat", 1},
        {"fs.copy", "copy", 2}, {"window.open", "open", 0},
    };
    for (unsigned i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        const int n = commands[i].count;
        if (!strcmp(action, commands[i].action) && n == argc - 3) {
            const bool open_app = !strcmp(action, "window.open");
            const char *args[] = {"ai", commands[i].verb,
                open_app ? app : (n ? argv[3] : 0), n == 2 ? argv[4] : 0};
            *out = (struct json_output){0};
            return build(open_app ? 3 : n + 2, args, out);
        }
    }
    return false;
}

int main(int argc, char **argv) {
    bool audit = false;
    while (argc > 1) {
        if (!audit && !strcmp(argv[1], "--audit")) {
            audit = true;
        } else if (argc > 2 && !strcmp(argv[1], "--timeout")) {
            const char *p = argv[2];
            timeout = 0;
            while (*p >= '0' && *p <= '9' && timeout <= 60) {
                timeout = timeout * 10U + (unsigned)(*p++ - '0');
            }
            if (*p || !timeout || timeout > 60) {
                puts("ai: timeout must be 1..60 seconds");
                return 2;
            }
            --argc;
            ++argv;
        } else {
            break;
        }
        --argc;
        ++argv;
    }
    struct json_output out = {0};
    const bool ask = argc >= 3 && argc <= 5 && !strcmp(argv[1], "ask");
    if ((audit && argc > 1 && !strcmp(argv[1], "request")) ||
            !build(ask ? 3 : argc, (const char *const *)argv, &out)) {
        puts("ai suggest 'PHRASE' | ask 'PHRASE' [EXPR | PATH | SRC DST]");
        puts("ai [--audit] info | self | net | windows | calc EXPR | stat PATH");
        puts("ai [--audit] open Calculator|Counter|Files | preview SRC DST | copy SRC DST");
        puts("ai request < request.json    (1..2048 bytes)");
        puts("Set a deadline with --timeout SECONDS before the command.");
        return 2;
    }
    deadline = (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) +
        (uint64_t)timeout * UINT64_C(1000000000);
    if (ask) {
        struct json_doc proposal;
        const int code = submit(out.text, out.length, &proposal);
        if (code) {
            return code;
        }
        if (!follow(&proposal, argc, argv, &out)) {
            puts("ai: check operands with ai suggest 'PHRASE'");
            return 2;
        }
    }
    const int result = submit(out.text, out.length, 0);
    if (audit && result != 2) {
        static const char message[] = "{\"protocol\":\"" AI_PROTOCOL "\",\"request_id\":\"audit\","
            "\"action\":\"system.audit\",\"arguments\":{\"id\":\"cli\"}}";
        if (submit(message, sizeof(message) - 1, 0)) {
            return 2;
        }
    }
    return result;
}
