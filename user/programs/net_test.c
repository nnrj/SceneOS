#include "../network/stack.h"

#define CHECK(test) do { if (!(test)) { puts("net_test failed  " #test); return __LINE__; } } while (0)
#define LOCAL UINT32_C(0xc000020f)
#define REMOTE UINT32_C(0xc633640a)

int tcp_test(void);
int tcp_test_child(void);

static uint64_t deadline(void) {
    return clock_ns() + 3 * SECOND;
}

static int run(size_t argc, const char *const *argv, int code) {
    const int64_t pid = spawn(argc, argv);
    struct scene_exit_status status;
    return pid > 0 && waitpid((uint64_t)pid, &status) == pid && status.code == code && !status.fault;
}

static int entropy(void) {
    uint8_t first[SCENE_RANDOM_MAX] = {0}, next[SCENE_RANDOM_MAX] = {0};
    CHECK(scene_random(first, 0) == -SCENE_EINVAL);
    CHECK(scene_random(first, sizeof(first) + 1) == -SCENE_EINVAL);
    CHECK(scene_call(SCENE_SYS_RANDOM, (uintptr_t)first, 1, 1, 0) == -SCENE_EINVAL);
    CHECK(scene_random(0, 1) == -SCENE_EFAULT);
    const uint64_t until = deadline();
    unsigned partial = 0;
    for (unsigned i = 0; i < 5; ++i) {
        unsigned done = 0;
        while (done < sizeof(next)) {
            const int n = scene_random(next + done, sizeof(next) - done);
            CHECK(clock_ns() < until);
            if (n == -SCENE_EAGAIN) {
                (void)sleep_until(clock_ns() + SECOND / 100);
                continue;
            }
            CHECK(n > 0 && (unsigned)n <= sizeof(next) - done);
            if ((unsigned)n < sizeof(next) - done) {
                ++partial;
            }
            done += (unsigned)n;
        }
        CHECK(memcmp(next, first, sizeof(next)));
        memcpy(first, next, sizeof(first));
    }
    puts("Entropy bounds and replenishment verified");
    if (partial) {
        puts("Entropy short reads verified");
    }
    return 0;
}

static int permissions(void) {
    const int64_t server = service_pid(SCENE_SERVICE_NETWORK);
    CHECK(server > 0 && service_pid(0) == -SCENE_EINVAL);
    struct scene_nic_info info;
    CHECK(device(SCENE_NIC_INFO, &info, sizeof(info)) == -SCENE_EACCES);
    CHECK(device(SCENE_NIC_TRANSMIT, &info, sizeof(info)) == -SCENE_EACCES);
    CHECK(send_message((uint64_t)server, "X", 1, 0) == -SCENE_EACCES);
    const char *fake[] = {"/bin/netd"};
    CHECK(run(1, fake, 1) && service_pid(SCENE_SERVICE_NETWORK) == server);
    struct scene_request r = {.size = NET_HEADER};
    struct net_message m = {.version = 1, .method = UDP_SEND, .length = 1};
    memcpy(r.bytes, &m, NET_HEADER);
    CHECK(request_call((uint64_t)server, &r, deadline()) == (int)NET_HEADER);
    memcpy(&m, r.bytes, NET_HEADER);
    CHECK(m.result == -SCENE_EINVAL && !m.length);
    CHECK(udp_open(68) == -SCENE_EACCES);
    const int sock = udp_open(5000);
    CHECK(sock > 0 && udp_open(5000) == -SCENE_EADDRINUSE);
    const char *client[] = {"/bin/net_test", "owner"};
    const int64_t pid = spawn(2, client);
    struct scene_exit_status status;
    CHECK(pid > 0 && send_message((uint64_t)pid, &sock, sizeof(sock), deadline()) == sizeof(sock));
    CHECK(waitpid((uint64_t)pid, &status) == pid && status.fault == 7 && status.code == 0);
    const int recycled = udp_open(5001);
    CHECK(recycled > 0 && !udp_close(recycled) && !udp_close(sock) && udp_close(sock) == -SCENE_EBADF);
    int sockets[32];
    for (unsigned i = 0; i < 32; ++i) {
        sockets[i] = udp_open(0);
        CHECK(sockets[i] > 0);
    }
    CHECK(udp_open(0) == -SCENE_ENOSPC);
    for (unsigned i = 0; i < 32; ++i) {
        CHECK(!udp_close(sockets[i]));
    }
    puts("Network service permissions and socket reclamation verified");
    return 0;
}

static int datagrams(void) {
    uint32_t ip;
    CHECK(net_parse_ipv4("198.51.100.10", &ip) && ip == REMOTE &&
          !net_parse_ipv4("192.0.2.256", &ip) && !net_parse_ipv4("192..0.2", &ip));
    CHECK(!net_ping(LOCAL, deadline(), 0));
    CHECK(net_ping(0xc00002ffU, deadline(), 0) == -SCENE_EINVAL);
    CHECK(net_ping(0xc0000264U, clock_ns() + SECOND / 8, 0) == -SCENE_ETIMEDOUT);
    const int sock = udp_open(7000);
    CHECK(sock > 0);
    struct net_peer peer = {.address = LOCAL, .port = 7000}, sender;
    uint8_t message[NET_UDP_MAX], buffer[NET_UDP_MAX];
    CHECK(udp_send(sock, &peer, message, NET_UDP_MAX + 1, deadline()) == -SCENE_EMSGSIZE);
    CHECK(udp_receive(sock, 0, 0, 0, clock_ns() + SECOND / 12) == -SCENE_ETIMEDOUT);
    for (uint8_t i = 0; i < 5; ++i) {
        CHECK(udp_send(sock, &peer, &i, 1, deadline()) == 1);
    }
    for (unsigned i = 0; i < 4; ++i) {
        CHECK(udp_receive(sock, &sender, buffer, 1, deadline()) == 1 && buffer[0] == i &&
              sender.address == LOCAL && sender.port == 7000);
    }
    peer = (struct net_peer){.address = REMOTE, .port = 7001};
    for (unsigned i = 0; i < 72; ++i) {
        const unsigned n = i == 71 ? NET_UDP_MAX : (i * 43U) % NET_UDP_MAX;
        for (unsigned j = 0; j < n; ++j) {
            message[j] = (uint8_t)(i + 7U * j);
        }
        CHECK(udp_send(sock, &peer, message, n, deadline()) == (int)n);
        if (n) {
            CHECK(udp_receive(sock, &sender, buffer, n - 1U, deadline()) == -SCENE_EMSGSIZE);
        }
        CHECK(udp_receive(sock, &sender, buffer, sizeof(buffer), deadline()) == (int)n);
        CHECK(!memcmp(message, buffer, n) && sender.address == REMOTE && sender.port == 7001);
    }
    CHECK(!udp_close(sock));
    puts("Network datagrams, routing and bounds verified");
    return 0;
}

static int dns(void) {
    uint32_t address = 0;
    CHECK(!net_resolve("198.51.100.10", 0, &address) && address == REMOTE);
    CHECK(net_resolve("bad..label", deadline(), &address) == -SCENE_EINVAL);
    CHECK(net_resolve("bad-.label", deadline(), &address) == -SCENE_EINVAL);
    CHECK(net_resolve("999.0.0.1", deadline(), &address) == -SCENE_EINVAL);
    CHECK(net_resolve("invalid.test", 0, &address) == -SCENE_EAGAIN);
    CHECK(net_resolve("silent.test", clock_ns() + SECOND / 3, &address) == -SCENE_ETIMEDOUT);
    CHECK(net_resolve("missing.test", deadline(), &address) == -SCENE_ENOENT);
    CHECK(net_resolve("empty.test", deadline(), &address) == -SCENE_ENOENT);
    CHECK(net_resolve("cycle.test", deadline(), &address) == -SCENE_EIO);
    CHECK(net_resolve("huge.test", deadline(), &address) == -SCENE_EMSGSIZE);
    CHECK(address == REMOTE);
    const char *names[] = {"AlIaS.test.", "step.test", "source.test", "invalid.test", "large.test"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        address = 0;
        CHECK(net_resolve(names[i], deadline(), &address) == 0 && address == REMOTE);
    }
    const char *resolve[] = {"/bin/net", "resolve", "host.test"};
    const char *ping[] = {"/bin/net", "ping", "host.test"};
    CHECK(run(3, resolve, 0) && run(3, ping, 0));
    puts("DNS source, question, compression, retry and aliases verified");
    return 0;
}

static int commands(void) {
    const char *info[] = {"/bin/net", "info"};
    const char *ping[] = {"/bin/net", "ping", "198.51.100.10"};
    const char *send[] = {"/bin/net", "send", "198.51.100.10", "9000", "send to peer"};
    const char *listen[] = {"/bin/net", "listen", "9001"};
    CHECK(run(2, info, 0) && run(3, ping, 0));
    const int64_t listener = spawn(3, listen);
    CHECK(listener > 0 && run(5, send, 0));
    struct scene_exit_status status;
    CHECK(waitpid((uint64_t)listener, &status) == listener && !status.fault && !status.code);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "tcp")) {
        return tcp_test_child();
    }
    if (argc == 2 && !strcmp(argv[1], "owner")) {
        struct scene_message m;
        int foreign;
        CHECK(receive_message(&m, deadline()) == sizeof(foreign) && m.sender == (uint64_t)getppid());
        memcpy(&foreign, m.bytes, sizeof(foreign));
        CHECK(udp_close(foreign) == -SCENE_EBADF && udp_open(5000) == -SCENE_EADDRINUSE);
        CHECK(udp_open(5001) > 0);
        __builtin_trap(); /* Exercise reclamation without close or normal exit. */
    }
    struct net_info info;
    const uint64_t limit = clock_ns() + 12 * SECOND;
    do {
        CHECK(!net_info(&info) && clock_ns() < limit);
        (void)sleep_until(clock_ns() + SECOND / 20);
    } while (!info.address);
    CHECK(info.address == LOCAL && info.gateway == 0xc0000201U && info.dns == 0xc0000202U &&
          info.netmask == 0xffffff00U && info.nic.link);
    CHECK(!entropy());
    CHECK(!permissions());
    CHECK(!datagrams());
    CHECK(!commands());
    const int sock = udp_open(7000);
    CHECK(sock > 0);
    const struct net_peer peer = {.address = REMOTE, .port = 9002};
    const uint64_t until = clock_ns() + 12 * SECOND;
    while (info.renewals == 0) {
        (void)sleep_until(clock_ns() + SECOND / 20);
        CHECK(!net_info(&info) && clock_ns() < until);
    }
    CHECK(udp_send(sock, &peer, "expire", 6, deadline()) == 6);
    CHECK(udp_receive(sock, 0, 0, 0, until) == -SCENE_ENETDOWN);
    do {
        (void)sleep_until(clock_ns() + SECOND / 20);
        CHECK(!net_info(&info) && clock_ns() < until);
    } while (info.lease_seconds < 15);
    CHECK(info.address == LOCAL && udp_close(sock) == -SCENE_EBADF);
    const int again = udp_open(7000);
    CHECK(again > 0 && again != sock && !udp_close(again));
    CHECK(!net_ping(REMOTE, deadline(), 0));
    puts("Network lease expiry, reacquisition and handle invalidation verified");
    CHECK(!dns());
    CHECK(!tcp_test());
    CHECK(info.invalid >= 5 && info.overflows == 1 && info.nic.received > 72 && info.nic.transmitted > 72);
    if (info.nic.interrupts) {
        puts("Network MSI-X delivery verified");
    }
    puts("Network commands and renewal verified");
    return 0;
}
