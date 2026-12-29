#ifndef SCENE_NETWORK_PROTOCOL_H
#define SCENE_NETWORK_PROTOCOL_H

#include <net.h>

enum net_method {
    NET_INFO = 1, NET_PING, UDP_OPEN, UDP_CLOSE, UDP_SEND, UDP_RECEIVE,
    TCP_CONNECT, TCP_LISTEN, TCP_ACCEPT, TCP_WRITE, TCP_READ, TCP_SHUTDOWN, TCP_CLOSE
};

struct net_message {
    uint32_t version, method;
    int32_t socket, result;
    struct net_peer peer;
    uint32_t length, capacity;
    union {
        uint64_t elapsed;
        struct net_info info;
        uint8_t bytes[NET_UDP_MAX];
    } payload;
};

#define NET_HEADER offsetof(struct net_message, payload)
_Static_assert(NET_HEADER == 32 && sizeof(struct net_message) <= SCENE_REQUEST_MAX,
    "Network RPC layout");

#endif
