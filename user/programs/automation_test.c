#include <automation.h>
#include <string.h>
#include "../automation/json.h"

#define REQ(id, action, args) "{\"protocol\":\"scene.ai/1\",\"request_id\":\"" id \
    "\",\"action\":\"" action "\",\"arguments\":" args
#define COPY_ARGS "{\"source\":\"/share/offsets.bin\",\"destination\":\"/data/aid.bin\"}"
#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)

static struct json_doc doc;
static char response[SCENE_REQUEST_MAX + 1];

static int call(const char *input, const char *expected) {
    const uint64_t now = (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
    const int n = ai_request(input, strlen(input), response, now + UINT64_C(2000000000));
    if (n < 1 || !json_parse(&doc, (const uint8_t *)response, (size_t)n)) {
        return 0;
    }
    const struct json_field *ok = json_take(&doc, 0, "ok");
    const char *error = json_string(&doc, 0, "error");
    const char *protocol = json_string(&doc, 0, "protocol");
    if (!protocol || strcmp(protocol, AI_PROTOCOL) || !ok || ok->type != JSON_BOOL) {
        return 0;
    }
    if (expected) {
        return !ok->number && error && !strcmp(error, expected);
    }
    struct json_field *result = json_take(&doc, 0, "result");
    return ok->number && !error && result && result->type == JSON_OBJECT;
}

static struct json_field *field(const char *name) {
    const struct json_field *result = json_take(&doc, 0, "result");
    return result ? json_take(&doc, (unsigned)(result - doc.fields), name) : 0;
}

static int number(const char *name, int64_t value) {
    const struct json_field *f = field(name);
    return f && f->type == JSON_UINT && f->number == (uint64_t)value;
}

static int matches(const char *name, const char *text) {
    const struct json_field *f = field(name);
    return f && f->type == JSON_STRING && !strcmp(f->text, text);
}

int automation_test(void) {
    const int64_t aid = service_pid(SCENE_SERVICE_AUTOMATION);
    CHECK(aid > 0 && service_pid(SCENE_SERVICE_INIT) == getppid());
    CHECK(scene_call(SCENE_SYS_REQUEST, SCENE_REQUEST_ALIVE, (uint64_t)aid, 0, 0) == -SCENE_EACCES);
    CHECK(request_parent(0) == -SCENE_ESRCH);
    const char *args[] = {"/bin/aid"};
    const int64_t child = spawn(1, args);
    struct scene_exit_status exited;
    CHECK(child > 0 && waitpid((uint64_t)child, &exited) == child && !exited.fault && exited.code == 1);
    CHECK(call("STOP", "invalid_json") && service_pid(SCENE_SERVICE_AUTOMATION) == aid);
    CHECK(call(REQ("self", "process.info", "{}") "}", 0) && number("pid", getpid()) &&
        number("parent", getppid()));
    CHECK(call(REQ("bad", "process.info", "{\"pid\":1}") "}", "unknown_field"));
    CHECK(call(REQ("bad", "system.info", "{}") ",\"sender\":1}", "unknown_field"));
    CHECK(call(REQ("bad", "process.info", "{}") ",\"\\u0061ction\":\"fs.copy\"}", "invalid_json"));
    CHECK(call(REQ("bad", "process.info", "{}") "}x", "invalid_json"));
    CHECK(call(REQ("bad", "shell.exec", "{}") "}", "unknown_action"));
    CHECK(call("{\"protocol\":\"scene.ai/2\",\"request_id\":\"x\"}", "unsupported_protocol"));
    CHECK(call("{\"request_id\":\"bad id\"}", "invalid_id"));
    CHECK(call("{\"x\":\"\\u0000\"}", "invalid_json"));
    CHECK(call("{\"x\":\"\\ud810\"}", "invalid_json"));
    CHECK(call("{\"x\":\"\\udfff\"}", "invalid_json"));
    CHECK(call("{\"x\":\"\\ud83d\\ude00\"}", "invalid_id"));
    CHECK(call("{\"x\":\"\xf0\x9f\x98\x80\"}", "invalid_id"));
    CHECK(call("{\"x\":\"\xc0\xaf\"}", "invalid_json"));
    CHECK(call("{\"x\":\"\xed\xa0\x80\"}", "invalid_json"));
    CHECK(call("{\"x\":\"\xe2\x82\"}", "invalid_json"));
    CHECK(call("{\"x\":\"\xef\xbf\xbd\"}", "invalid_id"));
    CHECK(call("{\"x\":18446744073709551616}", "invalid_json"));
    CHECK(call("{\"x\":18446744073709551615}", "invalid_id"));
    CHECK(call("{\"x\":01}", "invalid_json"));
    CHECK(call("{\"x\":{\"x\":{\"x\":{}}}}", "invalid_json"));
    CHECK(call(REQ("C", "system.calculate", "{\"expression\":\"(1+2)*\\u0037\"}") "}", 0) &&
        matches("value", "21"));
    CHECK(call(REQ("fail", "system.calculate", "{\"expression\":\"1/0\"}") "}", "invalid_expression"));
    CHECK(call(REQ("suggest", "system.propose", "{\"text\":\"打开计算器\"}") "}", 0) &&
        matches("action", "window.open") && matches("app", "Calculator") &&
        number("score", 1000) && number("operands", 0));
    CHECK(call(REQ("copy", "system.propose", "{\"text\":\"copy a file\"}") "}", 0) &&
        matches("action", "fs.copy") && matches("app", "") && number("operands", 2));
    CHECK(call(REQ("deny", "system.propose", "{\"text\":\"不要复制文件\"}") "}", "unknown_intent"));
    CHECK(call(REQ("inject", "system.propose", "{\"text\":\"copy\",\"source\":\"/bin/init\"}") "}",
        "unknown_field"));
    CHECK(call(REQ("confirm", "system.propose", "{\"text\":\"copy\"}")
        ",\"options\":{\"dry_run\":false}}", "invalid_options"));
    char large[SCENE_REQUEST_MAX + 1] = REQ("long", "system.propose", "{\"text\":\"");
    const size_t prefix = strlen(large);
    memset(large + prefix, 'a', 257);
    memcpy(large + prefix + 257, "\"}}", 4);
    CHECK(call(large, "invalid_arguments"));
    memset(large + prefix + 260, ' ', SCENE_REQUEST_MAX - prefix - 260);
    large[SCENE_REQUEST_MAX] = 0;
    CHECK(call(large, "invalid_arguments"));
    CHECK(call(REQ("time", "system.info", "{}") "}", 0) && number("cpu_mask", scene_cpu_available()));
    char first[256];
    CHECK(strlen(response) < sizeof(first));
    memcpy(first, response, strlen(response) + 1);
    CHECK(call(REQ("time", "system.info", "{}") "}", 0) && !strcmp(first, response));
    CHECK(call(REQ("time", "system.info", "{}") "} ", "id_conflict"));
    CHECK(call(REQ("time", "process.info", "{}") "}", "id_conflict"));
    CHECK(call(REQ("a", "fs.stat", "{\"path\":\"/data/../bin/init\"}") "}", "scope_denied"));
    CHECK(call(REQ("b", "fs.stat", "{\"path\":\"/data/\\u002e\\u002e/bin/init\"}") "}", "scope_denied"));
    CHECK(call(REQ("c", "fs.stat", "{\"path\":\"/share/offsets.bin\"}") "}", 0) && number("bytes", 4096));
    CHECK(call(REQ("cfg", "fs.stat", "{\"path\":\"/data/sCene.cFG\"}") "}", "scope_denied"));
    CHECK(call(REQ("tmp", "fs.copy", "{\"source\":\"/share/offsets.bin\","
        "\"destination\":\"/data/Scene.TmP\"}") "}", "scope_denied"));
    CHECK(call(REQ("d", "fs.copy", COPY_ARGS) ",\"options\":{\"overwrite\":true}}", "overwrite_forbidden"));
    CHECK(call(REQ("e", "fs.copy", COPY_ARGS) ",\"options\":{\"approved\":true}}", "unknown_field"));
    CHECK(call(REQ("f", "fs.copy", COPY_ARGS) ",\"options\":{\"dry_run\":1}}", "invalid_options"));
    CHECK(call(REQ("g", "fs.copy", COPY_ARGS) ",\"options\":{\"dry_run\":true}}", 0) &&
        number("bytes", 4096));
    CHECK(call(REQ("h", "fs.copy", COPY_ARGS) "}", "confirmation_unavailable"));
    CHECK(call(REQ("i", "window.open", "{\"app\":\"Terminal\"}") "}", "scope_denied"));
    CHECK(call(REQ("j", "window.open", "{\"app\":\"Files\"}") "}", "confirmation_unavailable"));
    CHECK(call(REQ("k", "window.list", "{}") "}", "unavailable"));
    CHECK(call(REQ("log", "system.audit", "{\"id\":\"h\"}") "}", 0) &&
        matches("outcome", "confirmation_unavailable") && matches("capability", "fs.create") &&
        matches("destination", "/data/aid.bin") && number("pid", getpid()));
    CHECK(call(REQ("log2", "system.audit", "{\"id\":\"absent\"}") "}", "not_found"));
    struct scene_stat info;
    CHECK(stat("/data/aid.bin", &info) == -SCENE_ENOENT);
    return 0;
}
