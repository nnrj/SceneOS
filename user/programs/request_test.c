#include <scene.h>
#include <string.h>

enum { CLIENTS = 8, ROUNDS = 16 };
static uint64_t now(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
}

static uint64_t deadline(void) {
    return now() + UINT64_C(5000000000);
}

static int64_t child(char mode) {
    const char arg[] = {mode, 0};
    const char *args[] = {"/bin/commands", "request", arg};
    return spawn(3, args);
}

static int joined(int64_t pid, unsigned fault) {
    struct scene_exit_status status;
    return pid > 0 && waitpid((uint64_t)pid, &status) == pid &&
        status.fault == fault && (fault || !status.code);
}

static int tell(uint64_t pid, uint64_t value) {
    return send_message(pid, &value, sizeof(value), deadline()) == sizeof(value);
}

static uint64_t get(uint64_t pid) {
    struct scene_message m;
    uint64_t value;
    if (receive_message(&m, deadline()) != sizeof(value) || m.sender != pid) {
        return 0;
    }
    memcpy(&value, m.bytes, sizeof(value));
    return value;
}

static int client(unsigned index) {
    const uint64_t parent = (uint64_t)getppid();
    unsigned mask = (unsigned)scene_cpu_available();
    while (index--) {
        mask &= mask - 1U;
        if (!mask) {
            mask = (unsigned)scene_cpu_available();
        }
    }
    if (scene_set_affinity(mask & (0U - mask))) {
        return 1;
    }
    for (unsigned i = 0; i < ROUNDS; ++i) {
        struct scene_request r = {.size = SCENE_REQUEST_MAX, .sender = parent, .token = 3};
        const uint8_t tag = (uint8_t)((unsigned)getpid() + i);
        memset(r.bytes, tag, sizeof(r.bytes));
        const uint64_t until = deadline();
        if (request_call(parent, &r, until) != 2 || r.size != 2 || r.sender != parent ||
            !r.token || r.deadline != until || r.bytes[0] != tag || r.bytes[1] != 42 ||
            r.bytes[2] || r.bytes[SCENE_REQUEST_MAX - 1] || r.reserved) {
            return 2;
        }
    }
    return 0;
}

int request_peer_test(char mode) {
    if (mode >= '0' && mode <= '7') {
        return client((unsigned)(mode - '0'));
    }
    const uint64_t parent = (uint64_t)getppid();
    struct scene_request r = {.size = 1, .bytes = {9, 9}};
    if (mode == 'c') {
        const uint64_t server = get(parent);
        if (!server || request_call(server, &r, deadline()) != -SCENE_EACCES ||
            !tell(parent, 1) || !get(parent) ||
            request_call(server, &r, deadline()) != -SCENE_EACCES) {
            return 3;
        }
        return 0;
    }
    if (mode == 'r') {
        const uint64_t peer = get(parent);
        if (!peer || scene_call(SCENE_SYS_ALLOW_SENDER, peer, 1, 0, 0) || !tell(parent, 1) ||
            request_next(&r, deadline()) != 1 || r.sender != peer || r.bytes[1] ||
            scene_call(SCENE_SYS_ALLOW_SENDER, peer, 0, 0, 0) ||
            request_reply(r.token, "x", 1) != -SCENE_ESRCH) {
            return 4;
        }
        return 0;
    }
    if (mode == 'f') {
        if (request_next(&r, deadline()) != 1 || r.sender != parent) {
            return 5;
        }
        __builtin_trap();
    }
    if (mode == 't') {
        if (request_next(&r, deadline()) != 1 || r.sender != parent ||
            !tell(parent, r.token) || !get(parent) ||
            request_peer(r.token) != -SCENE_ESRCH ||
            request_reply(r.token, "z", 1) != -SCENE_ESRCH) {
            return 6;
        }
        return 0;
    }
    if (mode == 'p') {
        const uint64_t peer = get(parent);
        if (!peer || scene_call(SCENE_SYS_ALLOW_SENDER, peer, 1, 0, 0) ||
            !tell(parent, 1) || request_next(&r, deadline()) != 1 || !tell(parent, r.token) ||
            !get(parent) || request_reply(r.token, "ok", 2) != 2) {
            return 8;
        }
        return 0;
    }
    if (mode == 's') {
        const uint64_t peer = get(parent);
        return peer && request_call(peer, &r, deadline()) == 2 && !memcmp(r.bytes, "ok", 2)
            ? 0 : 9;
    }
    return 7;
}

static int multiple(void) {
    int64_t pids[CLIENTS];
    unsigned rounds[CLIENTS] = {0};
    for (int i = 0; i < CLIENTS; ++i) {
        pids[i] = child((char)('0' + i));
        if (pids[i] <= 0) {
            return 1;
        }
    }
    if (request_next(0, deadline()) != -SCENE_EFAULT) {
        return 2;
    }
    uint64_t last = 0;
    for (unsigned i = 0; i < CLIENTS * ROUNDS; ++i) {
        struct scene_request r;
        if (request_next(&r, deadline()) != SCENE_REQUEST_MAX || r.token <= last ||
            request_peer(r.token) != (int64_t)r.sender ||
            request_call(r.sender, &r, deadline()) != -SCENE_EDEADLK ||
            request_reply(r.token, 0, 2) != -SCENE_EFAULT ||
            request_reply(r.token, "xx", SCENE_REQUEST_MAX + 1) != -SCENE_EINVAL) {
            return 3;
        }
        last = r.token;
        unsigned n = 0;
        while (n < CLIENTS && (uint64_t)pids[n] != r.sender) {
            ++n;
        }
        if (n == CLIENTS || rounds[n] >= ROUNDS) {
            return 4;
        }
        const uint8_t response[] = {(uint8_t)(r.sender + rounds[n]++), 42};
        for (size_t j = 0; j < sizeof(r.bytes); ++j) {
            if (r.bytes[j] != response[0]) {
                return 5;
            }
        }
        if (request_reply(r.token, response, 2) != 2 ||
            request_reply(r.token, response, 2) != -SCENE_ESRCH) {
            return 6;
        }
    }
    for (unsigned i = 0; i < CLIENTS; ++i) {
        if (!joined(pids[i], 0) || rounds[i] != ROUNDS) {
            return 7;
        }
    }
    return 0;
}

int request_test(void) {
    struct scene_request r = {.size = 1, .bytes = {17}};
    const uint64_t me = (uint64_t)getpid();
    const uint64_t parent = (uint64_t)getppid();
    if (request_next(&r, 0) != -SCENE_EAGAIN || request_call(me, &r, deadline()) != -SCENE_EINVAL ||
        request_call(parent, &r, 0) != -SCENE_EAGAIN ||
        request_call(parent, 0, deadline()) != -SCENE_EFAULT ||
        request_call(parent, &r, 1) != -SCENE_ETIMEDOUT ||
        request_next(&r, now() + 1000000U) != -SCENE_ETIMEDOUT) {
        return 1;
    }
    const int64_t failed = child('f');
    if (failed <= 0 || request_call((uint64_t)failed, &r, deadline()) != -SCENE_ESRCH ||
        !joined(failed, 7) || r.bytes[0] != 17) {
        return 2;
    }
    const int64_t timeout = child('t');
    if (timeout <= 0 || request_call((uint64_t)timeout, &r, now() + 350000000U) != -SCENE_ETIMEDOUT ||
        !get((uint64_t)timeout) || !tell((uint64_t)timeout, 1) || !joined(timeout, 0)) {
        return 3;
    }
    const int64_t receiver = child('r'), sender = child('c');
    if (sender <= 0 || receiver <= 0 || !tell((uint64_t)sender, (uint64_t)receiver) ||
        !get((uint64_t)sender) || !tell((uint64_t)receiver, (uint64_t)sender) ||
        !get((uint64_t)receiver) || !tell((uint64_t)sender, 1) ||
        !joined(receiver, 0) || !joined(sender, 0)) {
        return 4;
    }
    const int64_t host = child('p'), guest = child('s');
    if (host <= 0 || guest <= 0 || !tell((uint64_t)host, (uint64_t)guest) ||
        !get((uint64_t)host) || !tell((uint64_t)guest, (uint64_t)host)) {
        return 5;
    }
    const uint64_t token = get((uint64_t)host);
    if (!token || request_peer(token) != -SCENE_ESRCH ||
        request_reply(token, "no", 2) != -SCENE_ESRCH || !tell((uint64_t)host, 1) ||
        !joined(host, 0) || !joined(guest, 0)) {
        return 6;
    }
    const int result = multiple();
    return result ? 10 + result : 0;
}
