#ifndef SCENE_NET_STACK_H
#define SCENE_NET_STACK_H

#include "protocol.h"
#include "wire.h"
#include <stdbool.h>
#include <string.h>

#define BROADCAST UINT32_MAX
#define ETH_HEADER 14U
#define IP_HEADER 20U
#define IP_DATA_MAX 1480U

/* Protocol state is private to a single event loop in the trusted netd
 * process. Addresses are host integers. Wire fields may be unaligned. */
extern struct net_info network;
extern uint64_t tick;

struct task {
    uint64_t pid, token, started;
    struct net_message request;
};

int respond(struct task *t, int result, unsigned bytes);
int new_handle(void);
void tcp_progress(struct task *t);
void tcp_cancel(uint64_t token);
bool tcp_input(uint32_t src, const uint8_t *p, unsigned n);
int tcp_local(const uint8_t *p, unsigned n);
void tcp_step(void);
void tcp_reset(void);
void tcp_reclaim(void);

static inline bool unicast(uint32_t ip) {
    return (ip >> 24) && (ip >> 24) != 127 && (ip >> 24) < 224;
}

static inline bool local(uint32_t ip) {
    return !((ip ^ network.address) & network.netmask);
}

static inline bool host_address(uint32_t ip) {
    return unicast(ip) && (!local(ip) ||
        ((ip & ~network.netmask) && (ip | network.netmask) != BROADCAST));
}

static inline int device(uint64_t op, void *data, size_t bytes) {
    return (int)scene_call(SCENE_SYS_NIC, op, (uintptr_t)data, bytes, 0);
}

uint16_t checksum(const uint8_t *p, unsigned n, uint32_t sum);
uint32_t pseudo(uint32_t src, uint32_t dst, uint8_t type, unsigned n);
int ip_send(uint32_t dst, uint8_t type, const uint8_t *payload, unsigned n);
int datagram(uint16_t src, uint32_t dst, uint16_t port, const uint8_t *payload, unsigned n);
void ethernet_input(const uint8_t *p, unsigned n);
void arp_reset(void);
void echo_step(void);
void dhcp_step(void);
void dhcp_input(const uint8_t *p, unsigned n, uint32_t src, uint32_t dst);
void dhcp_reset(void);
void echo_input(uint32_t src, const uint8_t *p, unsigned n);
void udp_input(uint32_t src, uint16_t port, uint16_t dest, const uint8_t *p, unsigned n);
void service_call(const struct scene_request *r);
void service_step(void);
void service_reset(void);

#endif
