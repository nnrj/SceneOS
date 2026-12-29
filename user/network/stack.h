#ifndef SCENE_NET_STACK_H
#define SCENE_NET_STACK_H

#include "protocol.h"
#include <stdbool.h>
#include <string.h>

#define SECOND UINT64_C(1000000000)
#define BROADCAST UINT32_MAX
#define ETH_HEADER 14U
#define IP_HEADER 20U
#define IP_DATA_MAX 1480U

/* Protocol state is private to a single event loop in the trusted netd
 * process. Addresses are host integers. Wire fields may be unaligned. */
extern struct net_info network;
extern uint64_t tick;

static inline uint16_t get16(const uint8_t *p) {
    return (uint16_t)(((unsigned)p[0] << 8) | p[1]);
}

static inline uint32_t get32(const uint8_t *p) {
    return ((uint32_t)get16(p) << 16) | get16(p + 2);
}

static inline void put16(uint8_t *p, uint16_t n) {
    p[0] = (uint8_t)(n >> 8);
    p[1] = (uint8_t)n;
}

static inline void put32(uint8_t *p, uint32_t n) {
    put16(p, (uint16_t)(n >> 16));
    put16(p + 2, (uint16_t)n);
}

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

static inline uint64_t clock_ns(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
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
