#include "../network/protocol.h"
#include <errno.h>
#include <string.h>

static int failure(int error) {
    errno = error;
    return -error;
}

static int invoke(struct net_message *m, uint64_t deadline) {
    const int64_t server = service_pid(SCENE_SERVICE_NETWORK);
    if (server < 0) {
        return (int)server;
    }
    m->version = 1;
    struct scene_request r = {.size = (uint32_t)NET_HEADER + m->length};
    memcpy(r.bytes, m, r.size);
    const int n = request_call((uint64_t)server, &r, deadline);
    if (n < 0) {
        return n;
    }
    const uint32_t method = m->method;
    if (n < (int)NET_HEADER || (size_t)n > sizeof(*m) || r.sender != (uint64_t)server) {
        return failure(SCENE_EIO);
    }
    memcpy(m, r.bytes, (size_t)n);
    if (m->version != 1 || m->method != method || m->length != (size_t)n - NET_HEADER ||
        m->result < -4095) {
        return failure(SCENE_EIO);
    }
    return m->result < 0 ? failure(-m->result) : m->result;
}

static uint64_t short_deadline(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) + UINT64_C(2000000000);
}

int net_info(struct net_info *info) {
    if (!info) {
        return failure(SCENE_EINVAL);
    }
    struct net_message m = {.method = NET_INFO};
    const int r = invoke(&m, short_deadline());
    if (r < 0) {
        return r;
    }
    if (m.length != sizeof(*info)) {
        return failure(SCENE_EIO);
    }
    *info = m.payload.info;
    return 0;
}

int net_ping(uint32_t address, uint64_t deadline, uint64_t *time_ns) {
    struct net_message m = {.method = NET_PING, .peer.address = address};
    const int r = invoke(&m, deadline);
    if (r < 0) {
        return r;
    }
    if (m.length != sizeof(m.payload.elapsed)) {
        return failure(SCENE_EIO);
    }
    if (time_ns) {
        *time_ns = m.payload.elapsed;
    }
    return 0;
}

int udp_open(uint16_t port) {
    struct net_message m = {.method = UDP_OPEN, .peer.port = port};
    return invoke(&m, short_deadline());
}

int udp_close(int socket) {
    struct net_message m = {.method = UDP_CLOSE, .socket = socket};
    return invoke(&m, short_deadline());
}

int udp_send(int socket, const struct net_peer *peer, const void *data, size_t size, uint64_t deadline) {
    if (size > NET_UDP_MAX) {
        return failure(SCENE_EMSGSIZE);
    }
    if (!peer || (!data && size)) {
        return failure(SCENE_EINVAL);
    }
    struct net_message m = {.method = UDP_SEND, .socket = socket, .peer = *peer,
        .length = (uint32_t)size};
    if (size) {
        memcpy(m.payload.bytes, data, size);
    }
    return invoke(&m, deadline);
}

int udp_receive(int socket, struct net_peer *peer, void *data, size_t capacity, uint64_t deadline) {
    if (!data && capacity) {
        return failure(SCENE_EINVAL);
    }
    struct net_message m = {.method = UDP_RECEIVE, .socket = socket,
        .capacity = capacity > NET_UDP_MAX ? NET_UDP_MAX : (uint32_t)capacity};
    const int r = invoke(&m, deadline);
    if (r < 0) {
        return r;
    }
    if (m.length > capacity || m.length != (unsigned)r) {
        return failure(SCENE_EIO);
    }
    if (peer) {
        *peer = m.peer;
    }
    if (m.length) {
        memcpy(data, m.payload.bytes, m.length);
    }
    return r;
}

int net_parse_ipv4(const char *text, uint32_t *ip) {
    uint32_t result = 0;
    if (!text || !ip) {
        return 0;
    }
    for (unsigned i = 0; i < 4; ++i) {
        unsigned value = 0, n = 0;
        while (*text >= '0' && *text <= '9') {
            value = value * 10U + (unsigned)(*text++ - '0');
            if (++n > 3 || value > 255) {
                return 0;
            }
        }
        if (!n || *text != (i == 3 ? 0 : '.')) {
            return 0;
        }
        ++text;
        result = (result << 8) | value;
    }
    *ip = result;
    return 1;
}
