#include "stack.h"

enum state { DISCOVER, REQUEST, BOUND, RENEW, REBIND };
struct offer {
    uint8_t type;
    uint32_t server, mask, gateway, dns, seconds, t1, t2;
};

static struct {
    enum state state;
    uint32_t xid, server, address;
    uint64_t started, retry, delay, expires, renew, rebind;
} lease;

void dhcp_reset(void) {
    const uint32_t xid = lease.xid + 1U;
    memset(&lease, 0, sizeof(lease));
    lease.xid = (uint32_t)tick ^ get32(network.nic.mac + 2) ^ xid;
    lease.started = tick;
    lease.delay = SECOND;
    arp_reset();
    if (network.address) {
        network.address = network.netmask = network.gateway = network.dns = 0;
        network.lease_seconds = 0;
        service_reset();
    }
}

static bool parse(const uint8_t *p, unsigned n, struct offer *o) {
    while (n) {
        const unsigned key = *p++;
        --n;
        if (key == 255) {
            return o->type && unicast(o->server);
        }
        if (!key) {
            continue;
        }
        if (!n || *p > n - 1U) {
            return false;
        }
        const unsigned len = *p++;
        n -= len + 1U;
        if (key == 53) {
            if (len != 1 || o->type) {
                return false;
            }
            o->type = *p;
        } else if (key == 3 || key == 6) {
            if (!len || len % 4U) {
                return false;
            }
            if (key == 3) {
                o->gateway = get32(p);
            } else {
                o->dns = get32(p);
            }
        } else if (key == 1 || key == 51 || key == 54 || key == 58 || key == 59) {
            if (len != 4) {
                return false;
            }
            const uint32_t value = get32(p);
            switch (key) {
                case 1: o->mask = value; break;
                case 51: o->seconds = value; break;
                case 54: o->server = value; break;
                case 58: o->t1 = value; break;
                case 59: o->t2 = value; break;
            }
        }
        p += len;
    }
    return false;
}

void dhcp_input(const uint8_t *p, unsigned n, uint32_t src, uint32_t dst) {
    struct offer o = {0};
    if (lease.state == BOUND || n < 241 || p[0] != 2 || p[1] != 1 || p[2] != 6 ||
        get32(p + 4) != lease.xid || memcmp(p + 28, network.nic.mac, 6) ||
        get32(p + 236) != 0x63825363 || !parse(p + 240, n - 240, &o) ||
        (dst != BROADCAST && (!dst || (dst != get32(p + 16) && dst != network.address))) ||
        o.server != src || (lease.state != DISCOVER && lease.state != REBIND &&
        o.server != lease.server)) {
        ++network.invalid;
        return;
    }
    if (o.type == 6 && lease.state != DISCOVER) {
        dhcp_reset();
        lease.retry = tick + SECOND;
        return;
    }
    const uint32_t ip = get32(p + 16);
    if (o.type == 2 && lease.state == DISCOVER && unicast(ip) && ip != o.server) {
        lease.address = ip;
        lease.server = o.server;
        lease.state = REQUEST;
        lease.started = tick;
        lease.delay = SECOND;
        lease.retry = 0;
        return;
    }
    const uint32_t host = ~o.mask;
    if (o.type != 5 || lease.state == DISCOVER || ip != lease.address || !o.mask ||
        (host & (host + 1U)) || !(ip & host) || (ip & host) == host ||
        (o.gateway && (!unicast(o.gateway) || ((o.gateway ^ ip) & o.mask) ||
            !(o.gateway & host) || (o.gateway & host) == host || o.gateway == ip)) ||
        (o.dns && !unicast(o.dns)) || o.seconds < 4) {
        ++network.invalid;
        return;
    }
    const uint64_t duration = o.seconds * SECOND;
    uint64_t first = duration / 2, second = duration - duration / 8;
    if (o.t1 && o.t1 < o.t2 && o.t2 < o.seconds) {
        first = o.t1 * SECOND;
        second = o.t2 * SECOND;
    }
    if (!network.address) {
        puts("netd DHCP lease acquired");
    } else {
        ++network.renewals;
        puts("netd DHCP lease renewed");
    }
    if (network.address != ip || network.netmask != o.mask || network.gateway != o.gateway) {
        arp_reset();
    }
    network.address = ip;
    network.netmask = o.mask;
    network.gateway = o.gateway;
    network.dns = o.dns;
    network.lease_seconds = o.seconds;
    lease.state = BOUND;
    lease.server = o.server;
    lease.renew = tick + first;
    lease.rebind = tick + second;
    lease.expires = tick + duration;
    if (o.seconds == UINT32_MAX) {
        lease.renew = lease.rebind = lease.expires = UINT64_MAX;
    }
}

static int send_dhcp(void) {
    uint8_t p[300] = {1, 1, 6};
    put32(p + 4, lease.xid);
    const uint64_t age = (tick - lease.started) / SECOND;
    put16(p + 8, age > UINT16_MAX ? UINT16_MAX : (uint16_t)age);
    if (network.address) {
        put32(p + 12, network.address);
    } else {
        put16(p + 10, 0x8000);
    }
    memcpy(p + 28, network.nic.mac, 6);
    put32(p + 236, 0x63825363);
    unsigned pos = 240;
    p[pos++] = 53;
    p[pos++] = 1;
    p[pos++] = lease.state == DISCOVER ? 1 : 3;
    p[pos++] = 61;
    p[pos++] = 7;
    p[pos++] = 1;
    memcpy(p + pos, network.nic.mac, 6);
    pos += 6;
    if (lease.state == REQUEST) {
        p[pos++] = 50;
        p[pos++] = 4;
        put32(p + pos, lease.address);
        pos += 4;
        p[pos++] = 54;
        p[pos++] = 4;
        put32(p + pos, lease.server);
        pos += 4;
    }
    const uint8_t want[] = {55, 6, 1, 3, 6, 51, 58, 59, 255};
    memcpy(p + pos, want, sizeof(want));
    return datagram(68, lease.state == RENEW ? lease.server : BROADCAST, 67, p, sizeof(p));
}

void dhcp_step(void) {
    if (!network.nic.link) {
        return;
    }
    if (network.address && tick >= lease.expires) {
        dhcp_reset();
    } else if (lease.state == BOUND && tick >= lease.renew) {
        lease.state = RENEW;
        ++lease.xid;
        lease.started = tick;
        lease.retry = 0;
        lease.delay = SECOND;
    } else if (lease.state == RENEW && tick >= lease.rebind) {
        lease.state = REBIND;
        lease.retry = 0;
        lease.delay = SECOND;
    } else if (lease.state == REQUEST && tick - lease.started >= 12 * SECOND) {
        dhcp_reset();
    }
    if (network.address && lease.expires != UINT64_MAX) {
        network.lease_seconds = (lease.expires - tick + SECOND - 1) / SECOND;
    }
    if (lease.state == BOUND || tick < lease.retry) {
        return;
    }
    if (send_dhcp() == -SCENE_EAGAIN) {
        lease.retry = tick + SECOND / 10;
        return;
    }
    lease.retry = tick + lease.delay;
    if (lease.delay < 8 * SECOND) {
        lease.delay *= 2;
    }
}
