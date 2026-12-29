#include "tcp.h"

struct stream streams[STREAMS];

struct stream *tcp_allocate(uint64_t owner) {
    for (unsigned i = 0; i < STREAMS; ++i) {
        struct stream *s = streams + i;
        if (s->state != FREE) {
            continue;
        }
        const int id = new_handle();
        if (id < 0) {
            return 0;
        }
        memset(s, 0, sizeof(*s));
        s->handle = id;
        s->owner = owner;
        s->state = DIAL;
        s->mss = 536;
        s->rto = SECOND;
        s->threshold = RING;
        s->probe_delay = SECOND;
        return s;
    }
    return 0;
}

void tcp_free(struct stream *s) {
    s->state = FREE;
    s->owner = s->token = 0;
    s->parent = 0;
}

struct stream *tcp_listener(uint16_t port) {
    for (unsigned i = 0; i < STREAMS; ++i) {
        if (streams[i].state == LISTEN && streams[i].local_port == port) {
            return streams + i;
        }
    }
    return 0;
}

static bool taken(uint16_t port, bool listening) {
    for (unsigned i = 0; i < STREAMS; ++i) {
        const struct stream *s = streams + i;
        if (s->state != FREE && s->state != DONE && s->local_port == port &&
            (!listening || s->state == LISTEN || !s->passive)) {
            return true;
        }
    }
    return !listening && tcp_reserved(port);
}

static void release(struct stream *s) {
    if (s->state == LISTEN) {
        for (unsigned i = 0; i < STREAMS; ++i) {
            if (streams[i].parent == s->handle) {
                tcp_abort(streams + i);
            }
        }
        tcp_free(s);
    } else if (s->state == TIME_WAIT) {
        s->owner = 0;
    } else if (s->state == DONE) {
        tcp_free(s);
    } else if (s->state == DIAL || s->state == SYN_SENT || s->state == SYN_RECEIVED ||
               s->rx_count) {
        /* Closing with unread data is abortive. */
        tcp_abort(s);
    } else {
        s->shutdown = true;
        s->owner = 0;
        s->expires = tick + 120 * SECOND;
        tcp_output(s);
    }
}

void tcp_reclaim(void) {
    for (unsigned i = 0; i < STREAMS; ++i) {
        struct stream *s = streams + i;
        if (s->owner && !s->parent &&
            scene_call(SCENE_SYS_NIC, SCENE_NIC_ALIVE, s->owner, 0, 0) == 0) {
            release(s);
        }
    }
}

void tcp_cancel(uint64_t token) {
    for (unsigned i = 0; i < STREAMS; ++i) {
        if (streams[i].token == token) {
            tcp_abort(streams + i);
        }
    }
}

static void listen_port(struct task *t) {
    const uint16_t port = t->request.peer.port;
    tcp_reclaim();
    if (port < 1024 || taken(port, true)) {
        (void)respond(t, port < 1024 ? -SCENE_EACCES : -SCENE_EADDRINUSE, 0);
        return;
    }
    struct stream *s = tcp_allocate(t->pid);
    if (!s) {
        (void)respond(t, -SCENE_ENOSPC, 0);
        return;
    }
    s->state = LISTEN;
    s->local_port = port;
    if (!respond(t, s->handle, 0)) {
        tcp_free(s);
    }
}

static void accept_child(struct task *t, int listener) {
    struct stream *first = 0;
    for (unsigned i = 0; i < STREAMS; ++i) {
        struct stream *s = streams + i;
        if (s->parent == listener && (s->state == ESTABLISHED || s->state == CLOSE_WAIT) &&
            (!first || s->handle < first->handle)) {
            first = s;
        }
    }
    if (first) {
        t->request.peer = first->remote;
        if (respond(t, first->handle, 0)) {
            first->parent = 0;
            first->expires = 0;
        }
    }
}

static void dial(struct task *t) {
    const struct net_peer peer = t->request.peer;
    if (!peer.port || !host_address(peer.address)) {
        (void)respond(t, -SCENE_EINVAL, 0);
        return;
    }
    if (!local(peer.address) && !network.gateway) {
        (void)respond(t, -SCENE_ENETUNREACH, 0);
        return;
    }
    uint32_t initial, random;
    int result = tcp_random(&initial);
    if (!result) {
        result = tcp_random(&random);
    }
    if (result < 0) {
        if (result != -SCENE_EAGAIN) {
            (void)respond(t, result, 0);
        }
        return;
    }
    uint16_t port = 0;
    for (unsigned i = 0; i < 256; ++i) {
        const uint16_t candidate = (uint16_t)(49152U | ((random + i) & 16383U));
        if (!taken(candidate, false)) {
            port = candidate;
            break;
        }
    }
    struct stream *s = port ? tcp_allocate(t->pid) : 0;
    if (!s) {
        (void)respond(t, -SCENE_ENOSPC, 0);
        return;
    }
    s->local_port = port;
    s->remote = peer;
    s->token = t->token;
    s->initial = s->una = s->next = initial;
    s->expires = tick + 180 * SECOND;
    t->started = (uint64_t)s->handle;
    tcp_output(s);
}

static void receive_data(struct task *t, struct stream *s) {
    const unsigned n = smaller(t->request.capacity, s->rx_count);
    if (!n && !s->eof && t->request.capacity) {
        return;
    }
    const unsigned first = smaller(n, RING - s->rx_head);
    memcpy(t->request.payload.bytes, s->rx + s->rx_head, first);
    memcpy(t->request.payload.bytes + first, s->rx, n - first);
    if (respond(t, (int)n, n) && n) {
        s->rx_head = (s->rx_head + n) % RING;
        s->rx_count -= n;
        s->ack = true;
        tcp_output(s);
    }
}

static void send_data(struct task *t, struct stream *s) {
    if (s->shutdown) {
        (void)respond(t, -SCENE_EPIPE, 0);
        return;
    }
    const unsigned n = smaller(t->request.length, RING - s->tx_count);
    if (!n && t->request.length) {
        return;
    }
    const unsigned pos = (s->tx_head + s->tx_count) % RING;
    const unsigned first = smaller(n, RING - pos);
    memcpy(s->tx + pos, t->request.payload.bytes, first);
    memcpy(s->tx, t->request.payload.bytes + first, n - first);
    /* Commit only after the kernel accepts the reply. The next request
     * cannot run concurrently with us inside the netd event loop. */
    if (respond(t, (int)n, 0)) {
        s->tx_count += n;
        tcp_output(s);
    }
}

void tcp_progress(struct task *t) {
    const struct net_message *m = &t->request;
    if (m->method == TCP_LISTEN) {
        listen_port(t);
        return;
    }
    if (m->method == TCP_CONNECT && !t->started) {
        tcp_reclaim();
        dial(t);
        return;
    }
    struct stream *s = 0;
    for (unsigned i = 0; i < STREAMS; ++i) {
        struct stream *candidate = streams + i;
        if (candidate->owner == t->pid && !candidate->parent &&
            (m->method == TCP_CONNECT ? candidate->token == t->token :
             candidate->handle == m->socket && !candidate->token)) {
            s = candidate;
            break;
        }
    }
    if (!s) {
        (void)respond(t, -SCENE_EBADF, 0);
    } else if (m->method == TCP_CLOSE) {
        if (respond(t, 0, 0)) {
            release(s);
        }
    } else if (s->error) {
        (void)respond(t, s->error, 0);
        if (s->token) {
            tcp_free(s);
        }
    } else if (m->method == TCP_CONNECT) {
        if (s->state == ESTABLISHED || s->state == CLOSE_WAIT) {
            if (respond(t, s->handle, 0)) {
                s->token = 0;
            } else {
                tcp_abort(s);
            }
        }
    } else if (s->state == LISTEN && m->method == TCP_ACCEPT) {
        accept_child(t, s->handle);
    } else if (s->state == LISTEN || m->method == TCP_ACCEPT) {
        (void)respond(t, -SCENE_ENOTCONN, 0);
    } else if (m->method == TCP_READ) {
        receive_data(t, s);
    } else if (m->method == TCP_WRITE) {
        send_data(t, s);
    } else if (m->method == TCP_SHUTDOWN && respond(t, 0, 0)) {
        s->shutdown = true;
        tcp_output(s);
    }
}
