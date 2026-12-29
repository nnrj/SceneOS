#include <net.h>
#include <string.h>

static uint64_t now(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
}

static void text(const char *s) {
    (void)write_all(1, s, strlen(s));
}

static void number(uint64_t n) {
    char reverse[21];
    size_t i = sizeof(reverse);
    do {
        reverse[--i] = (char)('0' + n % 10U);
        n /= 10;
    } while (n);
    (void)write_all(1, reverse + i, sizeof(reverse) - i);
}

static void ip(uint32_t address) {
    for (unsigned i = 0; i < 4; ++i) {
        if (i) {
            text(".");
        }
        number((address >> (24 - 8 * i)) & 255U);
    }
}

static int status(void) {
    struct net_info info;
    if (net_info(&info)) {
        puts("Network unavailable");
        return 1;
    }
    text(info.nic.kind == SCENE_NET_VIRTIO ? "virtio-net " : "e1000 ");
    text(info.nic.link ? "up  " : "down  ");
    const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 6; ++i) {
        const uint8_t b = info.nic.mac[i];
        const char pair[] = {hex[b >> 4], hex[b & 15U], 0};
        if (i) {
            text(":");
        }
        text(pair);
    }
    text("\nIPv4 ");
    ip(info.address);
    text("  mask ");
    ip(info.netmask);
    text("\nGateway ");
    ip(info.gateway);
    text("  DNS ");
    ip(info.dns);
    text("\nLease ");
    number(info.lease_seconds);
    text(" s  RX ");
    number(info.nic.received);
    text("  TX ");
    number(info.nic.transmitted);
    text("  errors ");
    number(info.invalid + info.overflows + info.nic.drops);
    text("\n");
    return 0;
}

static uint16_t port_number(const char *s) {
    unsigned port = 0;
    while (*s) {
        if (*s < '0' || *s > '9') {
            return 0;
        }
        port = port * 10U + (unsigned)(*s++ - '0');
        if (port > 65535U) {
            return 0;
        }
    }
    return (uint16_t)port;
}

static int report(int code) {
    text("net  error ");
    number((uint32_t)-code);
    text("\n");
    return 1;
}

int main(int argc, char **argv) {
    if (argc == 1 || (argc == 2 && !strcmp(argv[1], "info"))) {
        return status();
    }
    uint32_t address;
    const uint64_t until = now() + UINT64_C(5000000000);
    if (argc == 3 && (!strcmp(argv[1], "ping") || !strcmp(argv[1], "resolve"))) {
        const int resolved = net_resolve(argv[2], until, &address);
        if (resolved < 0) {
            return report(resolved);
        }
        if (!strcmp(argv[1], "resolve")) {
            ip(address);
            text("\n");
            return 0;
        }
        uint64_t ns = 0;
        const int result = net_ping(address, until, &ns);
        if (result < 0) {
            return report(result);
        }
        text("Reply from ");
        ip(address);
        text("  ");
        number(ns / 1000U);
        puts(" us");
        return 0;
    }
    const int listen = argc == 3 && !strcmp(argv[1], "listen") && port_number(argv[2]);
    if (listen || (argc == 5 && !strcmp(argv[1], "send") && port_number(argv[3]))) {
        if (!listen) {
            const int resolved = net_resolve(argv[2], until, &address);
            if (resolved < 0) {
                return report(resolved);
            }
        }
        const int sock = udp_open(listen ? port_number(argv[2]) : 0);
        if (sock < 0) {
            return report(sock);
        }
        int n;
        if (listen) {
            uint8_t data[NET_UDP_MAX];
            n = udp_receive(sock, 0, data, sizeof(data), until);
            if (n >= 0 && write_all(1, data, (size_t)n)) {
                n = -SCENE_EIO;
            }
        } else {
            const struct net_peer peer = {.address = address, .port = port_number(argv[3])};
            n = udp_send(sock, &peer, argv[4], strlen(argv[4]), until);
        }
        (void)udp_close(sock);
        return n < 0 ? report(n) : 0;
    }
    puts("usage  net [info] | net resolve host | net ping host | net send host port text | net listen port");
    return 2;
}
