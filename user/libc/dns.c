#include <net.h>
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include "../network/wire.h"

enum { DNS_LIMIT = 512, DNS_PORT = 53, MAX_ALIASES = 8, IGNORE = 1, FOLLOW, TRUNCATED };

struct name {
    unsigned size;
    uint8_t bytes[255];
};

static uint8_t fold(uint8_t c) {
    return c >= 'A' && c <= 'Z' ? (uint8_t)(c + ('a' - 'A')) : c;
}

static bool encode(const char *text, struct name *name) {
    unsigned pos = 0;
    bool numeric = true;
    while (*text) {
        if (pos >= sizeof(name->bytes) - 2 || *text == '-') {
            return false;
        }
        const unsigned begin = pos++;
        while (*text && *text != '.') {
            const uint8_t c = fold((uint8_t)*text++);
            if (pos >= sizeof(name->bytes) - 1 || pos - begin > 63) {
                return false;
            }
            if (c < '0' || c > '9') {
                if (c != '-' && (c < 'a' || c > 'z')) {
                    return false;
                }
                numeric = false;
            }
            name->bytes[pos++] = c;
        }
        if (pos == begin + 1 || name->bytes[pos - 1] == '-') {
            return false;
        }
        name->bytes[begin] = (uint8_t)(pos - begin - 1);
        if (*text) {
            ++text;
        }
    }
    name->bytes[pos++] = 0;
    name->size = pos;
    return !numeric;
}

/* Keep wire labels, including their lengths, for exact case-folded matching.
 * A jump can only refer to an earlier, fully encoded suffix. Lower the read
 * limit at each jump so a label cannot lead back through the same pointer. */
static bool decode(const uint8_t *p, unsigned size, unsigned *offset, struct name *out) {
    unsigned pos = *offset, end = 0, used = 0, jumps = 0;
    while (pos < size) {
        const unsigned len = p[pos++];
        if ((len & 0xc0U) == 0xc0U) {
            if (pos >= size || ++jumps > 64) {
                return false;
            }
            if (!end) {
                end = pos + 1;
            }
            size = pos - 1;
            pos = ((len & 63U) << 8) | p[pos];
            if (pos < 12 || pos >= size) {
                return false;
            }
            continue;
        }
        if (len > 63 || size - pos < len || used + 1 + len > sizeof(out->bytes)) {
            return false;
        }
        out->bytes[used++] = (uint8_t)len;
        if (!len) {
            out->size = used;
            *offset = end ? end : pos;
            return true;
        }
        for (unsigned i = 0; i < len; ++i) {
            out->bytes[used++] = fold(p[pos++]);
        }
    }
    return false;
}

static bool same(const struct name *a, const struct name *b) {
    return a->size == b->size && !memcmp(a->bytes, b->bytes, a->size);
}

struct lookup {
    struct name names[1 + MAX_ALIASES];
    unsigned depth;
    uint32_t result;
};

static int parse(struct lookup *q, const uint8_t *p, unsigned n, uint16_t id) {
    if (n < 12 || get16(p) != id || (get16(p + 2) & 0xf840U) != 0x8000U || get16(p + 4) != 1) {
        return IGNORE;
    }
    const unsigned initial = q->depth;
    unsigned start = 12;
    struct name owner;
    if (!decode(p, n, &start, &owner) || !same(&owner, q->names + initial) ||
        n - start < 4 || get32(p + start) != 0x00010001U) {
        return IGNORE;
    }
    if (p[2] & 2U) {
        return TRUNCATED;
    }
    start += 4;
    const unsigned answers = get16(p + 6);
    const unsigned total = answers + get16(p + 8) + get16(p + 10);
    /* Scan again for each CNAME so the final address may precede the alias.
     * Skip unrelated owners and never use authority or additional data. */
    unsigned depth = initial;
    for (;;) {
        unsigned pos = start;
        bool alias = false, address = false;
        struct name next;
        uint32_t ip = 0;
        for (unsigned i = 0; i < total; ++i) {
            if (!decode(p, n, &pos, &owner) || n - pos < 10) {
                return IGNORE;
            }
            const unsigned type = get16(p + pos), cls = get16(p + pos + 2);
            const unsigned len = get16(p + pos + 8);
            pos += 10;
            if (len > n - pos) {
                return IGNORE;
            }
            if (i < answers && cls == 1 && same(&owner, q->names + depth)) {
                if (type == 1) {
                    if (len != 4 || alias) {
                        return IGNORE;
                    }
                    if (!address) {
                        ip = get32(p + pos);
                        address = true;
                    }
                } else if (type == 5) {
                    unsigned offset = pos;
                    if (alias || address || !decode(p, n, &offset, &next) || offset != pos + len) {
                        return IGNORE;
                    }
                    alias = true;
                }
            }
            pos += len;
        }
        if (pos != n) {
            return IGNORE;
        }
        const unsigned error = p[3] & 15U;
        if (error) {
            return error == 3 ? -SCENE_ENOENT : -SCENE_EIO;
        }
        if (address) {
            q->result = ip;
            return 0;
        }
        if (!alias) {
            q->depth = depth;
            return depth != initial ? FOLLOW : -SCENE_ENOENT;
        }
        if (depth == MAX_ALIASES) {
            return -SCENE_EIO;
        }
        for (unsigned j = 0; j <= depth; ++j) {
            if (same(q->names + j, &next)) {
                return -SCENE_EIO;
            }
        }
        ++depth;
        memcpy(q->names[depth].bytes, next.bytes, next.size);
        q->names[depth].size = next.size;
    }
}

static int open_query(uint64_t until, uint16_t *id) {
    for (unsigned i = 0; i < 16; ++i) {
        uint8_t bytes[4];
        unsigned got = 0;
        while (got < sizeof(bytes)) {
            const uint64_t now = clock_ns();
            if (now >= until) {
                return -SCENE_ETIMEDOUT;
            }
            const int n = scene_random(bytes + got, sizeof(bytes) - got);
            if (n == -SCENE_EAGAIN) {
                const uint64_t step = now + SECOND / 100;
                (void)sleep_until(step < until ? step : until);
            } else if (n < 0) {
                return n;
            } else {
                got += (unsigned)n;
            }
        }
        *id = get16(bytes);
        const int sock = udp_open((uint16_t)(49152U | get16(bytes + 2)));
        if (sock != -SCENE_EADDRINUSE) {
            return sock;
        }
    }
    return -SCENE_EADDRINUSE;
}

enum { TCP_DNS_LIMIT = 4096 };

static int exact(int sock, uint8_t *buffer, unsigned size, uint64_t until, bool writing) {
    unsigned offset = 0;
    while (offset < size) {
        const unsigned left = size - offset;
        const int n = writing ? tcp_write(sock, buffer + offset, left, until) :
                                tcp_read(sock, buffer + offset, left, until);
        if (n <= 0) {
            return n ? n : -SCENE_EIO;
        }
        offset += (unsigned)n;
    }
    return 0;
}

static int fallback(struct lookup *q, const struct net_peer *ns, const uint8_t *question,
                    unsigned length, uint64_t until) {
    const int sock = tcp_connect(ns, until);
    if (sock < 0) {
        return sock;
    }
    uint8_t bytes[TCP_DNS_LIMIT + 2];
    put16(bytes, (uint16_t)length);
    memcpy(bytes + 2, question, length);
    int r = exact(sock, bytes, length + 2, until, true);
    if (!r) {
        r = exact(sock, bytes, 2, until, false);
    }
    if (!r) {
        const unsigned n = get16(bytes);
        r = n > TCP_DNS_LIMIT ? -SCENE_EMSGSIZE : exact(sock, bytes, n, until, false);
        if (!r) {
            r = parse(q, bytes, n, get16(question));
            if (r == IGNORE || r == TRUNCATED) {
                r = -SCENE_EIO;
            }
        }
    }
    (void)tcp_close(sock);
    return r;
}

static int exchange(struct lookup *q, const struct net_peer *ns, int sock, uint16_t id, uint64_t until) {
    const struct name *name = q->names + q->depth;
    uint8_t question[12 + 255 + 4] = {0};
    put16(question, id);
    put16(question + 2, 0x0100);
    put16(question + 4, 1);
    memcpy(question + 12, name->bytes, name->size);
    put32(question + 12 + name->size, 0x00010001);
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const int result = udp_send(sock, ns, question, 16 + name->size, until);
        if (result < 0) {
            return result;
        }
        const uint64_t retry = clock_ns() + (SECOND << attempt);
        for (;;) {
            struct net_peer from;
            uint8_t data[NET_UDP_MAX];
            const int n = udp_receive(sock, &from, data, sizeof(data), retry < until ? retry : until);
            if (n == -SCENE_ETIMEDOUT && retry < until) {
                break;
            }
            if (n < 0) {
                return n;
            }
            if (from.address != ns->address || from.port != ns->port || n > DNS_LIMIT) {
                continue;
            }
            const int answer = parse(q, data, (unsigned)n, id);
            if (answer != IGNORE) {
                return answer == TRUNCATED ? fallback(q, ns, question, name->size + 16, until) : answer;
            }
        }
    }
    return -SCENE_ETIMEDOUT;
}

static int resolve(const char *name, uint64_t until, uint32_t *ip) {
    if (!name || !ip) {
        return -SCENE_EINVAL;
    }
    if (net_parse_ipv4(name, ip)) {
        return 0;
    }
    struct lookup q = {0};
    if (!encode(name, q.names)) {
        return -SCENE_EINVAL;
    }
    if (!until || clock_ns() >= until) {
        return until ? -SCENE_ETIMEDOUT : -SCENE_EAGAIN;
    }
    struct net_info info;
    const int status = net_info(&info);
    if (status < 0) {
        return status;
    }
    if (!info.address || !info.dns) {
        return -SCENE_ENETDOWN;
    }
    const struct net_peer server = {.address = info.dns, .port = DNS_PORT};
    for (;;) {
        uint16_t id;
        const int sock = open_query(until, &id);
        if (sock < 0) {
            return sock;
        }
        const int answer = exchange(&q, &server, sock, id, until);
        (void)udp_close(sock);
        if (answer != FOLLOW) {
            if (!answer) {
                *ip = q.result;
            }
            return answer;
        }
    }
}

int net_resolve(const char *name, uint64_t deadline, uint32_t *ip) {
    const int result = resolve(name, deadline, ip);
    if (result < 0) {
        errno = -result;
    }
    return result;
}
