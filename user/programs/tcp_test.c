#include "../network/stack.h"

#define REQUIRE(test) do { if (!(test)) { puts("TCP check failed  " #test); return __LINE__; } } while (0)
#define LOCAL UINT32_C(0xc000020f)
#define REMOTE UINT32_C(0xc633640a)

static uint64_t until(void) {
    return clock_ns() + 7 * SECOND;
}

static int push(int socket, const uint8_t *data, unsigned size) {
    unsigned sent = 0;
    const uint64_t limit = until();
    while (sent < size) {
        const int n = tcp_write(socket, data + sent, size - sent, limit);
        REQUIRE(n > 0 && (unsigned)n <= size - sent);
        sent += (unsigned)n;
    }
    return 0;
}

static int pull(int socket, uint8_t *data, unsigned size) {
    unsigned got = 0;
    const uint64_t limit = until();
    while (got < size) {
        unsigned room = size - got;
        if (room > 601) {
            room = 601;
        }
        const int n = tcp_read(socket, data + got, room, limit);
        REQUIRE(n > 0 && (unsigned)n <= room);
        got += (unsigned)n;
    }
    return 0;
}

enum { LOCAL_SIZE = 24891 };
static uint8_t content[LOCAL_SIZE];

int tcp_test_child(void) {
    struct scene_message m;
    int foreign;
    REQUIRE(receive_message(&m, until()) == sizeof(foreign) && m.sender == (uint64_t)getppid());
    memcpy(&foreign, m.bytes, sizeof(foreign));
    REQUIRE(tcp_close(foreign) == -SCENE_EBADF && tcp_listen(8020) == -SCENE_EADDRINUSE);
    const struct net_peer peer = {.address = LOCAL, .port = 8020};
    const int socket = tcp_connect(&peer, until());
    REQUIRE(socket > 0 && tcp_accept(socket, 0, until()) == -SCENE_ENOTCONN);
    for (unsigned i = 0; i < LOCAL_SIZE; ++i) {
        content[i] = (uint8_t)(13U * i + 1U);
    }
    REQUIRE(!push(socket, content, LOCAL_SIZE));
    REQUIRE(!tcp_shutdown(socket));
    REQUIRE(tcp_write(socket, content, 1, until()) == -SCENE_EPIPE);
    REQUIRE(!pull(socket, content, LOCAL_SIZE));
    REQUIRE(tcp_read(socket, content, 1, until()) == 0);
    for (unsigned i = 0; i < LOCAL_SIZE; ++i) {
        REQUIRE(content[i] == (uint8_t)(19U * i + 5U));
    }
    REQUIRE(!tcp_close(socket) && tcp_close(socket) == -SCENE_EBADF);
    return 0;
}

static int wire_client(void) {
    struct net_peer peer = {.address = REMOTE, .port = 8012};
    REQUIRE(tcp_connect(&peer, until()) == -SCENE_ECONNREFUSED);
    peer.port = 8013;
    REQUIRE(tcp_connect(&peer, clock_ns() + SECOND / 4) == -SCENE_ETIMEDOUT);
    peer.port = 8014;
    const int reset = tcp_connect(&peer, until());
    REQUIRE(reset > 0 && tcp_write(reset, "abort", 5, until()) == 5);
    REQUIRE(tcp_read(reset, content, 1, until()) == -SCENE_ECONNRESET);
    REQUIRE(!tcp_close(reset));
    peer.port = 8010;
    const int socket = tcp_connect(&peer, until());
    REQUIRE(socket > 0);
    REQUIRE(tcp_read(socket, content, 1, clock_ns() + SECOND / 10) == -SCENE_ETIMEDOUT);
    for (unsigned i = 0; i < 12033; ++i) {
        content[i] = (uint8_t)(17U * i + 8U);
    }
    REQUIRE(!push(socket, content, 12033));
    REQUIRE(!tcp_shutdown(socket));
    REQUIRE(!pull(socket, content, 2933));
    for (unsigned i = 0; i < 2933; ++i) {
        REQUIRE(content[i] == (uint8_t)(23U * i + 9U));
    }
    REQUIRE(tcp_read(socket, content, 1, until()) == 0);
    REQUIRE(!tcp_close(socket));
    puts("TCP wire client, retransmission, persist, wrapped sequence and FIN verified");
    return 0;
}

static int wire_listener(void) {
    const int listener = tcp_listen(8021);
    REQUIRE(listener > 0);
    const int control = udp_open(0);
    const struct net_peer target = {.address = REMOTE, .port = 9003};
    REQUIRE(control > 0 && udp_send(control, &target, "start", 5, until()) == 5);
    struct net_peer peer;
    const int socket = tcp_accept(listener, &peer, until());
    REQUIRE(socket > 0 && peer.address == REMOTE && peer.port == 8022);
    REQUIRE(!tcp_close(listener));
    REQUIRE(!pull(socket, content, 8) && !memcmp(content, "request!", 8));
    REQUIRE(tcp_read(socket, content, 1, until()) == 0);
    REQUIRE(!push(socket, (const uint8_t *)"response!", 9));
    REQUIRE(!tcp_close(socket));
    /* close queues the FIN. Wait for independent confirmation that the
     * peer received the response and FIN before stopping the VM. */
    const struct net_peer barrier = {.address = REMOTE, .port = 9004};
    REQUIRE(udp_send(control, &barrier, "done", 4, until()) == 4);
    REQUIRE(udp_receive(control, &peer, content, 9, until()) == 9 && peer.address == REMOTE &&
            peer.port == 9004 && !memcmp(content, "confirmed", 9));
    REQUIRE(!udp_close(control));
    puts("TCP wire listener and peer close verified");
    return 0;
}

static int64_t start(const char *line) {
    const char *args[] = {"/bin/sh", "-c", line};
    return spawn(3, args);
}

static int joined(int64_t pid) {
    struct scene_exit_status status;
    return pid > 0 && waitpid((uint64_t)pid, &status) == pid && !status.code && !status.fault;
}

static int verify_file(const char *path, const char *expected) {
    const int fd = open(path, SCENE_O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    const int64_t n = read(fd, content, sizeof(content));
    return !close(fd) && n == (int64_t)strlen(expected) && !memcmp(content, expected, (size_t)n);
}

static int shell(void) {
    const int64_t server = start("echo response | net serve 8033 | upper > /data/request.txt");
    REQUIRE(server > 0);
    /* A connection refused before the listener runs has no side effects
     * on that listener. Retry the client pipeline until it is ready. */
    const uint64_t limit = until();
    do {
        (void)sleep_until(clock_ns() + SECOND / 8);
        REQUIRE(clock_ns() < limit);
    } while (!joined(start("echo my request | net connect 192.0.2.15 8033 > /data/reply.txt")));
    REQUIRE(joined(server));
    REQUIRE(verify_file("/data/request.txt", "MY REQUEST\n"));
    REQUIRE(verify_file("/data/reply.txt", "response\n"));
    puts("TCP shell pipes and FAT32 request and reply verified");
    return 0;
}

int tcp_test(void) {
    const struct net_peer absent = {.address = LOCAL, .port = 8030};
    REQUIRE(tcp_connect(&absent, until()) == -SCENE_ECONNREFUSED);
    REQUIRE(tcp_listen(80) == -SCENE_EACCES);
    const int listener = tcp_listen(8020);
    REQUIRE(listener > 0);
    REQUIRE(tcp_accept(listener, 0, clock_ns() + SECOND / 10) == -SCENE_ETIMEDOUT);
    const char *args[] = {"/bin/net_test", "tcp"};
    const int64_t child = spawn(2, args);
    REQUIRE(child > 0 && send_message((uint64_t)child, &listener, sizeof(listener), until()) == sizeof(listener));
    struct net_peer peer;
    const int socket = tcp_accept(listener, &peer, until());
    REQUIRE(socket > 0 && peer.address == LOCAL && peer.port >= 49152);
    REQUIRE(!tcp_close(listener));
    (void)sleep_until(clock_ns() + SECOND / 6);
    REQUIRE(!pull(socket, content, LOCAL_SIZE));
    REQUIRE(tcp_read(socket, content, 1, until()) == 0);
    for (unsigned i = 0; i < LOCAL_SIZE; ++i) {
        REQUIRE(content[i] == (uint8_t)(13U * i + 1U));
        content[i] = (uint8_t)(19U * i + 5U);
    }
    REQUIRE(!push(socket, content, LOCAL_SIZE));
    REQUIRE(!tcp_close(socket));
    struct scene_exit_status status;
    REQUIRE(waitpid((uint64_t)child, &status) == child && !status.code && !status.fault);
    puts("TCP local connect, listen, isolation, backpressure and half close verified");
    REQUIRE(!wire_client());
    REQUIRE(!wire_listener());
    REQUIRE(!shell());
    return 0;
}
