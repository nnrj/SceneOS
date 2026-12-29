#include "stack.h"

enum { SOCKETS = 32, PACKETS = 4, PENDING = 32 };

struct packet {
    struct net_peer peer;
    unsigned length;
    uint8_t bytes[NET_UDP_MAX];
};

struct endpoint {
    uint64_t pid;
    int handle;
    uint16_t port;
    unsigned head, count;
    struct packet queue[PACKETS];
};

static struct endpoint endpoints[SOCKETS];
static struct task pending[PENDING];
static uint32_t handle;
static uint16_t ephemeral = 49152;
static uint64_t reap_at;

int new_handle(void) {
    return handle < INT32_MAX ? (int)++handle : -SCENE_ENOSPC;
}

static struct endpoint *find(uint64_t pid, int id) {
    for (unsigned i = 0; i < SOCKETS; ++i) {
        if (endpoints[i].pid == pid && endpoints[i].handle == id) {
            return endpoints + i;
        }
    }
    return 0;
}

static struct endpoint *bound(uint16_t port) {
    for (unsigned i = 0; i < SOCKETS; ++i) {
        if (endpoints[i].pid && endpoints[i].port == port) {
            return endpoints + i;
        }
    }
    return 0;
}

static void reclaim(void) {
    for (unsigned i = 0; i < SOCKETS; ++i) {
        struct endpoint *e = endpoints + i;
        if (e->pid && scene_call(SCENE_SYS_NIC, SCENE_NIC_ALIVE, e->pid, 0, 0) == 0) {
            e->pid = 0;
        }
    }
    tcp_reclaim();
    reap_at = tick + SECOND;
}

int respond(struct task *t, int result, unsigned bytes) {
    struct net_message *m = &t->request;
    m->result = result;
    m->length = bytes;
    const int n = request_reply(t->token, m, NET_HEADER + bytes);
    t->token = 0;
    return n > 0;
}

static void open_socket(struct task *t) {
    reclaim();
    uint16_t port = t->request.peer.port;
    if (!port) {
        for (unsigned i = 0; i <= SOCKETS; ++i) {
            port = ephemeral++;
            if (!ephemeral) {
                ephemeral = 49152;
            }
            if (!bound(port)) {
                break;
            }
        }
    }
    if (port < 1024 || bound(port)) {
        (void)respond(t, port < 1024 ? -SCENE_EACCES : -SCENE_EADDRINUSE, 0);
        return;
    }
    for (unsigned i = 0; i < SOCKETS && handle < INT32_MAX; ++i) {
        struct endpoint *e = endpoints + i;
        if (!e->pid) {
            e->port = port;
            e->pid = t->pid;
            e->handle = new_handle();
            e->head = e->count = 0;
            if (!respond(t, e->handle, 0)) {
                e->pid = 0;
            }
            return;
        }
    }
    (void)respond(t, -SCENE_ENOSPC, 0);
}

void udp_input(uint32_t src, uint16_t port, uint16_t dest, const uint8_t *p, unsigned n) {
    struct endpoint *e = bound(dest);
    if (!e) {
        return;
    }
    if (e->count == PACKETS) {
        ++network.overflows;
        return;
    }
    struct packet *b = &e->queue[(e->head + e->count) % PACKETS];
    b->length = n;
    b->peer = (struct net_peer){.address = src, .port = port};
    memcpy(b->bytes, p, n);
    ++e->count;
}

static void ping(struct task *t) {
    if (t->started) {
        return;
    }
    uint8_t packet[24] = {8};
    put32(packet + 4, (uint32_t)t->token);
    memcpy(packet + 8, &t->token, 8);
    t->started = clock_ns();
    memcpy(packet + 16, &t->started, 8);
    put16(packet + 2, checksum(packet, sizeof(packet), 0));
    const int result = ip_send(t->request.peer.address, 1, packet, sizeof(packet));
    if (result == -SCENE_EAGAIN) {
        t->started = 0;
    } else if (result < 0) {
        (void)respond(t, result, 0);
    }
}

void echo_input(uint32_t src, const uint8_t *p, unsigned n) {
    if (n != 24) {
        return;
    }
    for (unsigned i = 0; i < PENDING; ++i) {
        struct task *t = pending + i;
        if (t->token && t->request.method == NET_PING && t->request.peer.address == src &&
            t->started && get32(p + 4) == (uint32_t)t->token &&
            !memcmp(p + 8, &t->token, 8) && !memcmp(p + 16, &t->started, 8)) {
            t->request.payload.elapsed = clock_ns() - t->started;
            (void)respond(t, 0, sizeof(uint64_t));
            return;
        }
    }
}

static void progress(struct task *t) {
    struct net_message *m = &t->request;
    if (request_peer(t->token) != (int64_t)t->pid) {
        if (m->method == TCP_CONNECT) {
            tcp_cancel(t->token);
        }
        t->token = 0;
        return;
    }
    if (m->method == NET_INFO) {
        m->payload.info = network;
        (void)respond(t, 0, sizeof(network));
        return;
    }
    if (!network.address || !network.nic.link) {
        (void)respond(t, -SCENE_ENETDOWN, 0);
        return;
    }
    if (m->method == NET_PING) {
        if (!host_address(m->peer.address)) {
            (void)respond(t, -SCENE_EINVAL, 0);
        } else {
            ping(t);
        }
        return;
    }
    if (m->method >= TCP_CONNECT) {
        tcp_progress(t);
        return;
    }
    if (m->method == UDP_OPEN) {
        open_socket(t);
        return;
    }
    struct endpoint *e = find(t->pid, m->socket);
    if (!e) {
        (void)respond(t, -SCENE_EBADF, 0);
    } else if (m->method == UDP_CLOSE) {
        e->pid = 0;
        (void)respond(t, 0, 0);
    } else if (m->method == UDP_SEND) {
        if (!m->peer.port || !host_address(m->peer.address)) {
            (void)respond(t, -SCENE_EINVAL, 0);
            return;
        }
        const int result = datagram(e->port, m->peer.address, m->peer.port,
                                    m->payload.bytes, m->length);
        if (result != -SCENE_EAGAIN) {
            (void)respond(t, result < 0 ? result : (int)m->length, 0);
        }
    } else if (m->method == UDP_RECEIVE && e->count) {
        const struct packet *b = &e->queue[e->head];
        if (b->length > m->capacity) {
            (void)respond(t, -SCENE_EMSGSIZE, 0);
            return;
        }
        m->peer = b->peer;
        memcpy(m->payload.bytes, b->bytes, b->length);
        if (respond(t, (int)b->length, b->length)) {
            e->head = (e->head + 1U) % PACKETS;
            --e->count;
        }
    }
}

void service_call(const struct scene_request *r) {
    struct task reject = {.token = r->token};
    struct task *t = &reject;
    for (unsigned i = 0; i < PENDING; ++i) {
        if (!pending[i].token) {
            t = pending + i;
            break;
        }
    }
    *t = (struct task){.pid = r->sender, .token = r->token};
    struct net_message *m = &t->request;
    if (r->size < NET_HEADER || r->size > sizeof(*m)) {
        (void)respond(t, -SCENE_EINVAL, 0);
        return;
    }
    memcpy(m, r->bytes, r->size);
    if (m->version != 1 || m->method < NET_INFO || m->method > TCP_CLOSE ||
        m->length != r->size - NET_HEADER || m->length > NET_UDP_MAX ||
        (m->method != UDP_SEND && m->method != TCP_WRITE && m->length) ||
        m->capacity > NET_UDP_MAX ||
        m->peer.reserved || m->result) {
        (void)respond(t, -SCENE_EINVAL, 0);
    } else if (t == &reject) {
        (void)respond(t, -SCENE_EBUSY, 0);
    } else {
        progress(t);
    }
}

void service_reset(void) {
    for (unsigned i = 0; i < PENDING; ++i) {
        if (pending[i].token) {
            (void)respond(pending + i, -SCENE_ENETDOWN, 0);
        }
    }
    memset(endpoints, 0, sizeof(endpoints));
    tcp_reset();
}

void service_step(void) {
    if (tick >= reap_at) {
        reclaim();
    }
    tcp_step();
    for (unsigned i = 0; i < PENDING; ++i) {
        if (pending[i].token) {
            progress(pending + i);
        }
    }
}
