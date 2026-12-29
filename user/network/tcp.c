#include "tcp.h"

/* RFC 9293. No window scaling or offloads. Byte counts and outstanding
 * distances stay below 2^31, including across sequence number wrap. */
enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16, HEADER = 20, LOOP = 32, WAITING = 128 };

struct segment {
    struct net_peer remote;
    uint16_t port, mss, window;
    uint32_t seq, ack;
    unsigned flags, length;
    const uint8_t *data;
};

struct retired {
    struct net_peer remote;
    uint16_t port;
    uint32_t receive, next;
    uint64_t expires;
};

static struct retired quiet[WAITING];
static struct {
    unsigned n;
    uint8_t bytes[IP_DATA_MAX];
} loop[LOOP];
static unsigned head, count;

static bool before(uint32_t a, uint32_t b) {
    return a - b > INT32_MAX;
}

static bool match(struct net_peer a, struct net_peer b) {
    return a.address == b.address && a.port == b.port;
}

bool tcp_reserved(uint16_t port) {
    for (unsigned i = 0; i < WAITING; ++i) {
        if (quiet[i].port == port && quiet[i].expires > tick) {
            return true;
        }
    }
    return false;
}

void tcp_reset(void) {
    memset(streams, 0, sizeof(streams));
    memset(quiet, 0, sizeof(quiet));
    head = count = 0;
}

int tcp_random(uint32_t *word) {
    static uint8_t bytes[4];
    static unsigned have;
    while (have < sizeof(bytes)) {
        const int n = scene_random(bytes + have, sizeof(bytes) - have);
        if (n < 0) {
            return n;
        }
        have += (unsigned)n;
    }
    *word = get32(bytes);
    memset(bytes, 0, sizeof(bytes));
    have = 0;
    return 0;
}

/* Never reenter a connection while committing a transmission. */
int tcp_local(const uint8_t *p, unsigned n) {
    if (count == LOOP) {
        return -SCENE_EAGAIN;
    }
    const unsigned slot = (head + count++) % LOOP;
    loop[slot].n = n;
    memcpy(loop[slot].bytes, p, n);
    return 0;
}

static bool decode(struct segment *seg, uint32_t src, const uint8_t *p, unsigned n) {
    if (n < HEADER || n > IP_DATA_MAX || checksum(p, n, pseudo(src, network.address, 6, n))) {
        return false;
    }
    const unsigned offset = (p[12] >> 4) * 4U;
    if (offset < HEADER || offset > n || !get16(p) || !get16(p + 2) ||
        ((p[13] & SYN) && (p[13] & (RST | FIN)))) {
        return false;
    }
    *seg = (struct segment){
        .remote = {.address = src, .port = get16(p)}, .port = get16(p + 2),
        .seq = get32(p + 4), .ack = get32(p + 8), .flags = p[13], .window = get16(p + 14),
        .data = p + offset, .length = n - offset, .mss = 536
    };
    for (unsigned i = HEADER; i < offset;) {
        const unsigned kind = p[i++];
        if (!kind) {
            break;
        }
        if (kind == 1) {
            continue;
        }
        if (i >= offset || p[i] < 2 || (unsigned)p[i] - 1 > offset - i) {
            return false;
        }
        if (kind == 2 && (seg->flags & SYN)) {
            if (p[i] != 4 || !get16(p + i + 1)) {
                return false;
            }
            seg->mss = (uint16_t)smaller(get16(p + i + 1), MSS);
        }
        i += (unsigned)p[i] - 1;
    }
    return true;
}

static int emit(struct net_peer remote, uint16_t port, unsigned flags, uint32_t seq,
        uint32_t ack, unsigned window, const struct stream *s, unsigned length) {
    uint8_t packet[IP_DATA_MAX] = {0};
    const unsigned header = flags & SYN ? 24 : HEADER;
    put16(packet, port);
    put16(packet + 2, remote.port);
    put32(packet + 4, seq);
    put32(packet + 8, ack);
    packet[12] = (uint8_t)(header << 2);
    packet[13] = (uint8_t)flags;
    put16(packet + 14, (uint16_t)window);
    if (flags & SYN) {
        put16(packet + HEADER, 0x0204);
        put16(packet + HEADER + 2, MSS);
    }
    if (length) {
        const unsigned pos = (s->tx_head + (seq - s->una)) % RING;
        const unsigned first = smaller(length, RING - pos);
        memcpy(packet + header, s->tx + pos, first);
        memcpy(packet + header + first, s->tx, length - first);
    }
    const unsigned n = header + length;
    put16(packet + 16, checksum(packet, n, pseudo(network.address, remote.address, 6, n)));
    return ip_send(remote.address, 6, packet, n);
}

static void refuse(const struct segment *seg) {
    if (seg->flags & RST) {
        return;
    }
    if (seg->flags & ACK) {
        (void)emit(seg->remote, seg->port, RST, seg->ack, 0, 0, 0, 0);
    } else {
        const uint32_t ack = seg->seq + seg->length +
            ((seg->flags & (SYN | FIN)) ? 1U : 0U);
        (void)emit(seg->remote, seg->port, RST | ACK, 0, ack, 0, 0, 0);
    }
}

static void finish(struct stream *s, int error) {
    if (s->parent || !s->owner) {
        tcp_free(s);
    } else {
        s->state = DONE;
        s->error = error;
        s->eof = true;
        s->expires = 0;
    }
}

void tcp_abort(struct stream *s) {
    if (s->state >= SYN_RECEIVED && s->state < DONE) {
        (void)emit(s->remote, s->local_port, RST | ACK, s->next, s->receive, 0, 0, 0);
    }
    tcp_free(s);
}

/* Keep the tuple for two maximum segment lifetimes after an active close.
 * Never evict a live tuple to admit a new one. */
static void retire(struct stream *s) {
    for (unsigned i = 0; i < WAITING; ++i) {
        if (quiet[i].expires <= tick) {
            quiet[i] = (struct retired){s->remote, s->local_port, s->receive, s->next,
                                       tick + 240 * SECOND};
            finish(s, 0);
            return;
        }
    }
    s->state = TIME_WAIT;
    s->expires = tick + 240 * SECOND;
}

static uint64_t doubled(uint64_t interval) {
    return interval >= 30 * SECOND ? 60 * SECOND : interval * 2;
}

/* RFC 6298 with a 10 ms granularity. Never sample retransmissions. */
static void sample(struct stream *s, uint32_t ack) {
    if (!s->sample || before(ack, s->sample_end)) {
        return;
    }
    const uint64_t elapsed = tick > s->sample ? tick - s->sample : 1;
    s->sample = 0;
    if (!s->srtt) {
        s->srtt = elapsed;
        s->variation = elapsed / 2;
    } else {
        const uint64_t diff = elapsed > s->srtt ? elapsed - s->srtt : s->srtt - elapsed;
        s->variation = (3 * s->variation + diff) / 4;
        s->srtt = (7 * s->srtt + elapsed) / 8;
    }
    const uint64_t spread = 4 * s->variation;
    const uint64_t rto = s->srtt + (spread > SECOND / 100 ? spread : SECOND / 100);
    s->rto = rto < SECOND ? SECOND : rto > 60 * SECOND ? 60 * SECOND : rto;
}

static void timer(struct stream *s, uint32_t end) {
    if (!s->timeout) {
        s->timeout = tick + s->rto;
    }
    if (!s->sample && !s->retries && !s->probe) {
        s->sample = tick;
        s->sample_end = end;
    }
}

static bool transmit(struct stream *s, unsigned flags, uint32_t seq, unsigned length) {
    const int r = emit(s->remote, s->local_port, flags, seq, flags & ACK ? s->receive : 0,
                       RING - s->rx_count, s, length);
    if (r < 0) {
        if (r != -SCENE_EAGAIN) {
            finish(s, r);
        }
        return false;
    }
    s->ack = false;
    return true;
}

static void congestion_loss(struct stream *s) {
    s->threshold = larger((s->next - s->una) / 2, 2U * s->mss);
    s->cwnd = s->mss;
    s->credit = s->duplicates = 0;
}

static void persist(struct stream *s) {
    if (!s->persist) {
        s->persist = tick + s->rto;
        s->probe_delay = s->rto;
    }
    if (tick < s->persist) {
        return;
    }
    /* Retransmit a byte at the left edge, or probe with the first unsent
     * byte. A closed window is not evidence of packet loss. */
    const unsigned n = s->tx_count ? 1 : 0;
    if (transmit(s, ACK, n ? s->una : s->una - 1U, n)) {
        if (n && s->una == s->next) {
            ++s->next;
        }
        s->sample = 0;
        s->probe = true;
        s->probe_delay = doubled(s->probe_delay);
        s->persist = tick + s->probe_delay;
    }
}

void tcp_output(struct stream *s) {
    if (s->state < DIAL || s->state >= TIME_WAIT) {
        return;
    }
    const bool opening = s->state <= SYN_RECEIVED;
    const bool fin = s->state == FIN_WAIT_1 || s->state == LAST_ACK || s->state == CLOSING;
    if (!opening && !fin && !s->window && (s->tx_count ||
        (s->shutdown && s->state != FIN_WAIT_2))) {
        if (s->ack && !transmit(s, ACK, s->next, 0)) {
            return;
        }
        persist(s);
        return;
    }
    const bool expired = s->timeout && tick >= s->timeout;
    if (expired && s->retries >= 7) {
        finish(s, -SCENE_ETIMEDOUT);
        return;
    }
    if (opening) {
        if (s->state != DIAL && s->una != s->next && !expired && !s->retransmit) {
            return;
        }
        const unsigned flags = s->state == SYN_RECEIVED ? SYN | ACK : SYN;
        if (!transmit(s, flags, s->initial, 0)) {
            return;
        }
        if (s->state == DIAL) {
            s->state = SYN_SENT;
        }
        s->next = s->initial + 1;
    } else if (expired || s->retransmit) {
        const unsigned n = fin ? 0 : smaller(smaller(s->mss, s->next - s->una), s->window);
        if (!transmit(s, fin ? FIN | ACK : ACK, s->una, n)) {
            return;
        }
        if (!fin && (expired || !s->recovering)) {
            /* Do not send past a gap after a partial ACK. A peer can
             * discard every out-of-order byte following the first loss. */
            s->recovering = true;
            s->recover_end = s->next;
            congestion_loss(s);
        }
    }
    if (expired || s->retransmit) {
        if (expired) {
            s->rto = doubled(s->rto);
            ++s->retries;
        }
        s->timeout = tick + s->rto;
        s->sample = 0;
        s->retransmit = false;
        return;
    }
    if (opening) {
        timer(s, s->next);
        return;
    }
    if (!s->recovering && (s->state == ESTABLISHED || s->state == CLOSE_WAIT)) {
        const unsigned limit = smaller(s->tx_count, smaller(s->cwnd, s->window));
        for (unsigned i = 0; i < 8 && s->next - s->una < limit; ++i) {
            const unsigned n = smaller(s->mss, limit - (s->next - s->una));
            const bool last = s->next - s->una + n == s->tx_count;
            if (!transmit(s, last ? PSH | ACK : ACK, s->next, n)) {
                return;
            }
            s->next += n;
            timer(s, s->next);
        }
        if (s->shutdown && !s->tx_count && transmit(s, FIN | ACK, s->next, 0)) {
            s->state = s->state == ESTABLISHED ? FIN_WAIT_1 : LAST_ACK;
            ++s->next;
            timer(s, s->next);
            return;
        }
    }
    if (s->ack) {
        (void)transmit(s, ACK, s->next, 0);
    }
}

static void peer_syn(struct stream *s, const struct segment *seg) {
    s->receive = seg->seq + 1;
    s->mss = seg->mss;
    s->cwnd = s->retries ? s->mss : 2U * s->mss;
    s->window = seg->window;
    s->wl1 = seg->seq;
    s->wl2 = s->initial;
}

static void establish(struct stream *s, const struct segment *seg) {
    s->state = ESTABLISHED;
    s->wl2 = s->una = seg->ack;
    s->window = seg->window;
    s->timeout = 0;
    s->retransmit = false;
    s->expires = s->parent ? tick + 60 * SECOND : 0;
    if (s->retries) {
        s->rto = 3 * SECOND;
        s->cwnd = s->mss;
    }
    s->retries = 0;
    sample(s, seg->ack);
}

static void passive_open(const struct segment *seg) {
    struct stream *listener = tcp_listener(seg->port);
    if (!listener || (seg->flags & ACK)) {
        refuse(seg);
        return;
    }
    if (!(seg->flags & SYN) || (seg->flags & RST)) {
        return;
    }
    unsigned backlog = 0;
    for (unsigned i = 0; i < STREAMS; ++i) {
        if (streams[i].parent == listener->handle) {
            ++backlog;
        }
    }
    uint32_t initial;
    if (backlog >= BACKLOG || tcp_random(&initial)) {
        return;
    }
    struct stream *s = tcp_allocate(listener->owner);
    if (!s) {
        return;
    }
    s->state = SYN_RECEIVED;
    s->passive = true;
    s->parent = listener->handle;
    s->local_port = listener->local_port;
    s->remote = seg->remote;
    s->initial = s->next = s->una = initial;
    s->expires = tick + 60 * SECOND;
    peer_syn(s, seg);
    tcp_output(s);
}

static void grow(struct stream *s, unsigned n) {
    if (s->cwnd < s->threshold) {
        s->cwnd = smaller(s->cwnd + smaller(n, s->mss), RING);
    } else {
        s->credit += n;
        if (s->credit >= s->cwnd) {
            s->credit -= s->cwnd;
            s->cwnd = smaller(s->cwnd + s->mss, RING);
        }
    }
}

/* Returns false if the segment must not deliver any more data. */
static bool acknowledge(struct stream *s, const struct segment *seg) {
    if (before(s->next, seg->ack)) {
        s->ack = true;
        return false;
    }
    if (before(seg->ack, s->una)) {
        return true;
    }
    const bool duplicate = seg->ack == s->una && s->una != s->next && s->tx_count &&
        !seg->length && !(seg->flags & FIN) && seg->window == s->window && s->window;
    if (before(s->wl1, seg->seq) || (s->wl1 == seg->seq && !before(seg->ack, s->wl2))) {
        s->window = seg->window;
        s->wl1 = seg->seq;
        s->wl2 = seg->ack;
        if (s->window && s->persist) {
            s->persist = 0;
            s->retransmit = s->probe && seg->ack != s->next;
            s->probe = false;
        }
    }
    if (seg->ack == s->una) {
        if (duplicate && !s->recovering && ++s->duplicates == 3) {
            s->retransmit = true;
        }
        return true;
    }
    const unsigned advanced = seg->ack - s->una;
    s->una = seg->ack;
    s->retries = s->duplicates = 0;
    s->retransmit = false;
    sample(s, seg->ack);
    s->timeout = s->una == s->next ? 0 : tick + s->rto;
    if (s->state == FIN_WAIT_1) {
        s->state = FIN_WAIT_2;
    } else if (s->state == LAST_ACK) {
        finish(s, 0);
        return false;
    } else if (s->state == CLOSING) {
        retire(s);
        return false;
    } else {
        s->tx_head = (s->tx_head + advanced) % RING;
        s->tx_count -= advanced;
        if (s->recovering && before(s->una, s->recover_end)) {
            s->retransmit = true;
            return true;
        }
        s->recovering = false;
        grow(s, advanced);
    }
    return true;
}

static bool acceptable(const struct stream *s, const struct segment *seg) {
    const unsigned n = seg->length + ((seg->flags & (SYN | FIN)) ? 1U : 0U);
    const unsigned room = RING - s->rx_count;
    if (!room) {
        return !n && seg->seq == s->receive;
    }
    return seg->seq - s->receive < room || (n && seg->seq + n - 1 - s->receive < room);
}

static void consume(struct stream *s, uint32_t seq, const struct segment *seg) {
    if ((!seg->length && !(seg->flags & FIN)) || s->eof) {
        return;
    }
    if (!s->owner && seg->length) {
        tcp_abort(s);
        return;
    }
    s->ack = true;
    const unsigned room = RING - s->rx_count;
    if ((seg->flags & FIN) && seq + seg->length - s->receive < room && !s->fin_pending) {
        s->fin_pending = true;
        s->fin_at = seq + seg->length;
    }
    /* Out-of-window bytes are trimmed. Retain the first copy of overlaps. */
    for (unsigned i = 0; i < seg->length; ++i) {
        const unsigned delta = seq + i - s->receive;
        if (delta < room) {
            const unsigned slot = (s->rx_head + s->rx_count + delta) % RING;
            if (!s->present[slot]) {
                s->rx[slot] = seg->data[i];
                s->present[slot] = 1;
            }
        }
    }
    while (s->rx_count < RING) {
        if (s->fin_pending && s->fin_at == s->receive) {
            s->eof = true;
            ++s->receive;
            if (s->state == ESTABLISHED) {
                s->state = CLOSE_WAIT;
            } else if (s->state == FIN_WAIT_1) {
                s->state = CLOSING;
            } else if (s->state == FIN_WAIT_2) {
                (void)transmit(s, ACK, s->next, 0);
                if (s->state == FIN_WAIT_2) {
                    retire(s);
                }
            }
            return;
        }
        const unsigned slot = (s->rx_head + s->rx_count) % RING;
        if (!s->present[slot]) {
            break;
        }
        s->present[slot] = 0;
        ++s->receive;
        ++s->rx_count;
    }
}

static void handshake(struct stream *s, const struct segment *seg) {
    if ((seg->flags & ACK) && seg->ack != s->next) {
        refuse(seg);
        return;
    }
    if (seg->flags & RST) {
        if (seg->flags & ACK) {
            finish(s, -SCENE_ECONNREFUSED);
        }
        return;
    }
    if (!(seg->flags & SYN)) {
        return;
    }
    peer_syn(s, seg);
    if (seg->flags & ACK) {
        establish(s, seg);
        s->ack = true;
        consume(s, seg->seq + 1U, seg);
    } else {
        s->state = SYN_RECEIVED;
        s->retransmit = true;
    }
    tcp_output(s);
}

static void connected(struct stream *s, const struct segment *seg) {
    if (s->state == SYN_SENT) {
        handshake(s, seg);
        return;
    }
    if (s->state == TIME_WAIT) {
        if ((seg->flags & FIN) && seg->seq + seg->length + 1 == s->receive) {
            s->expires = tick + 240 * SECOND;
            (void)transmit(s, ACK, s->next, 0);
        }
        return;
    }
    if (s->state == SYN_RECEIVED && (seg->flags & SYN) && seg->seq + 1 == s->receive) {
        if (!s->passive && (seg->flags & ACK) && seg->ack == s->next && s->next != s->una) {
            establish(s, seg);
            s->ack = true;
            consume(s, seg->seq + 1U, seg);
            tcp_output(s);
            return;
        }
        if (seg->flags & ACK) {
            refuse(seg);
            return;
        }
        s->retransmit = true;
        tcp_output(s);
        return;
    }
    if (!acceptable(s, seg)) {
        if (!(seg->flags & RST)) {
            (void)transmit(s, ACK, s->next, 0);
        }
        return;
    }
    if (seg->flags & (RST | SYN)) {
        if ((seg->flags & RST) && seg->seq == s->receive) {
            finish(s, -SCENE_ECONNRESET);
        } else {
            (void)transmit(s, ACK, s->next, 0);
        }
        return;
    }
    if (!(seg->flags & ACK)) {
        return;
    }
    if (s->state == SYN_RECEIVED) {
        if (s->next == s->una || seg->ack != s->next) {
            refuse(seg);
            return;
        }
        establish(s, seg);
    } else if (!acknowledge(s, seg)) {
        tcp_output(s);
        return;
    }
    if (s->eof && (seg->length || (seg->flags & FIN))) {
        s->ack = true;
    }
    consume(s, seg->seq, seg);
    tcp_output(s);
}

bool tcp_input(uint32_t src, const uint8_t *p, unsigned n) {
    struct segment seg;
    if (!decode(&seg, src, p, n)) {
        return false;
    }
    for (unsigned i = 0; i < STREAMS; ++i) {
        struct stream *s = streams + i;
        if (s->state >= SYN_SENT && s->state < DONE && s->local_port == seg.port &&
            match(seg.remote, s->remote)) {
            connected(s, &seg);
            return true;
        }
    }
    for (unsigned i = 0; i < WAITING; ++i) {
        struct retired *w = quiet + i;
        if (tick < w->expires && w->port == seg.port && match(seg.remote, w->remote)) {
            if ((seg.flags & FIN) && seg.seq + seg.length + 1 == w->receive) {
                w->expires = tick + 240 * SECOND;
                (void)emit(w->remote, w->port, ACK, w->next, w->receive, 0, 0, 0);
            }
            return true;
        }
    }
    passive_open(&seg);
    return true;
}

void tcp_step(void) {
    for (unsigned i = 0; i < STREAMS; ++i) {
        struct stream *s = streams + i;
        if (s->state == FREE || s->state == LISTEN || s->state == DONE) {
            continue;
        }
        if (s->expires && s->expires <= tick) {
            finish(s, s->state == TIME_WAIT ? 0 : -SCENE_ETIMEDOUT);
        } else {
            tcp_output(s);
        }
    }
    for (unsigned budget = LOOP; count && budget; --budget) {
        if (!tcp_input(network.address, loop[head].bytes, loop[head].n)) {
            ++network.invalid;
        }
        head = (head + 1U) % LOOP;
        --count;
    }
}
