#ifndef SCENE_TCP_H
#define SCENE_TCP_H

#include "stack.h"

enum { STREAMS = 24, BACKLOG = 4, RING = 8192, MSS = 1460 };
enum tcp_state {
    FREE, LISTEN, DIAL, SYN_SENT, SYN_RECEIVED, ESTABLISHED, CLOSE_WAIT,
    FIN_WAIT_1, FIN_WAIT_2, CLOSING, LAST_ACK, TIME_WAIT, DONE
};

/* Single-threaded netd owns the table. A parent handle identifies an
 * unaccepted child. An active connect retains its request until handshake. */
struct stream {
    enum tcp_state state;
    uint64_t owner, token, expires;
    int handle, parent, error;
    struct net_peer remote;
    uint16_t local_port, mss;
    bool passive, ack, shutdown, eof, fin_pending, retransmit, probe;
    bool recovering;
    uint32_t fin_at, recover_end;
    uint32_t una, next, window, wl1, wl2, cwnd, threshold, credit;
    uint32_t receive, initial, sample_end;
    uint64_t rto, srtt, variation, timeout, sample, persist, probe_delay;
    unsigned retries, duplicates;
    /* tx holds all unacknowledged and unsent bytes. rx holds readable
     * bytes followed by sparse, unacknowledged out-of-order data. */
    unsigned tx_head, tx_count, rx_head, rx_count;
    uint8_t tx[RING], rx[RING], present[RING];
};

extern struct stream streams[STREAMS];

static inline unsigned smaller(unsigned a, unsigned b) {
    return a < b ? a : b;
}

static inline unsigned larger(unsigned a, unsigned b) {
    return a > b ? a : b;
}

struct stream *tcp_allocate(uint64_t owner);
struct stream *tcp_listener(uint16_t port);
int tcp_random(uint32_t *word);
bool tcp_reserved(uint16_t port);
void tcp_abort(struct stream *s);
void tcp_output(struct stream *s);
void tcp_free(struct stream *s);

#endif
