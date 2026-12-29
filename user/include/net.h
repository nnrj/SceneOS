#ifndef SCENE_USER_NET_H
#define SCENE_USER_NET_H

#include <scene.h>

/* Public API uses host integers, e.g. 0x0a000202 for 10.0.2.2. */
#define NET_UDP_MAX 1472U

struct net_info {
    struct scene_nic_info nic;
    uint32_t address, netmask, gateway, dns;
    uint64_t lease_seconds, renewals, invalid, overflows;
};

struct net_peer {
    uint32_t address;
    uint16_t port, reserved;
};

int net_info(struct net_info *info);
int net_ping(uint32_t address, uint64_t deadline, uint64_t *time_ns);
int udp_open(uint16_t port);
int udp_close(int socket);
int udp_send(int socket, const struct net_peer *peer, const void *data, size_t size, uint64_t deadline);
int udp_receive(int socket, struct net_peer *peer, void *data, size_t capacity, uint64_t deadline);
int net_parse_ipv4(const char *text, uint32_t *ip);
int net_resolve(const char *name, uint64_t deadline, uint32_t *ip);

int tcp_connect(const struct net_peer *peer, uint64_t deadline);
int tcp_listen(uint16_t port);
int tcp_accept(int listener, struct net_peer *peer, uint64_t deadline);
int tcp_write(int socket, const void *data, size_t size, uint64_t deadline);
int tcp_read(int socket, void *data, size_t capacity, uint64_t deadline);
int tcp_shutdown(int socket);
int tcp_close(int socket);

#endif
