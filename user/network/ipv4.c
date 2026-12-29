#include "stack.h"

static const uint8_t broadcast[6] = {255, 255, 255, 255, 255, 255};

struct neighbor {
    uint32_t ip;
    uint8_t mac[6];
    uint64_t expires, retry;
    bool ready;
};

static struct neighbor cache[16];
/* An inbound request can precede the first ARP exchange with its next
 * hop. Keep bounded, short-lived replies while resolution is in flight. */
static struct {
    uint64_t expires;
    uint32_t target;
    unsigned length;
    uint8_t data[IP_DATA_MAX];
} replies[4];
static uint16_t identifier;

uint16_t checksum(const uint8_t *p, unsigned n, uint32_t sum) {
    while (n >= 2) {
        sum += get16(p);
        p += 2;
        n -= 2;
    }
    if (n) {
        sum += (unsigned)*p << 8;
    }
    while (sum >> 16) {
        sum = (sum >> 16) + (sum & 0xffffU);
    }
    return (uint16_t)~sum;
}

uint32_t pseudo(uint32_t src, uint32_t dst, uint8_t type, unsigned n) {
    return (src >> 16) + (src & 65535U) + (dst >> 16) + (dst & 65535U) + type + n;
}

static int send_frame(const uint8_t *mac, uint16_t type, const uint8_t *data, unsigned n) {
    uint8_t bytes[SCENE_FRAME_MAX];
    memcpy(bytes, mac, 6);
    memcpy(bytes + 6, network.nic.mac, 6);
    put16(bytes + 12, type);
    memcpy(bytes + ETH_HEADER, data, n);
    const int result = device(SCENE_NIC_TRANSMIT, bytes, n + ETH_HEADER);
    return result < 0 ? result : 0;
}

void arp_reset(void) {
    memset(cache, 0, sizeof(cache));
    memset(replies, 0, sizeof(replies));
}

static void arp(uint32_t ip, const uint8_t *mac) {
    uint8_t p[28] = {0};
    put16(p, 1);
    put16(p + 2, 0x0800);
    p[4] = 6;
    p[5] = 4;
    put16(p + 6, mac ? 2 : 1);
    memcpy(p + 8, network.nic.mac, 6);
    put32(p + 14, network.address);
    if (mac) {
        memcpy(p + 18, mac, 6);
    }
    put32(p + 24, ip);
    (void)send_frame(mac ? mac : broadcast, 0x0806, p, sizeof(p));
}

static struct neighbor *entry(uint32_t ip, bool create) {
    struct neighbor *oldest = cache;
    for (unsigned i = 0; i < 16; ++i) {
        if (cache[i].ip == ip) {
            return &cache[i];
        }
        if (cache[i].expires < oldest->expires) {
            oldest = cache + i;
        }
    }
    if (!create) {
        return 0;
    }
    *oldest = (struct neighbor){.ip = ip};
    return oldest;
}

static bool arp_input(const uint8_t *src, const uint8_t *p, unsigned n) {
    if (!network.address) {
        return true;
    }
    if (n < 28 || get16(p) != 1 || get16(p + 2) != 0x0800 ||
        p[4] != 6 || p[5] != 4 || memcmp(src, p + 8, 6)) {
        return false;
    }
    const uint32_t ip = get32(p + 14);
    const uint16_t op = get16(p + 6);
    if (get32(p + 24) != network.address) {
        return true;
    }
    if (!ip && op == 1) {
        arp(ip, src);
        return true;
    }
    if (!host_address(ip) || !local(ip) || ip == network.address ||
        (op != 1 && (op != 2 || memcmp(network.nic.mac, p + 18, 6)))) {
        return false;
    }
    struct neighbor *e = entry(ip, op == 1);
    if (!e || (op == 2 && (!e->retry || e->expires <= tick))) {
        return false;
    }
    memcpy(e->mac, src, 6);
    e->expires = tick + 60 * SECOND;
    e->retry = 0;
    e->ready = true;
    if (op == 1) {
        arp(ip, src);
    }
    return true;
}

static const uint8_t *resolve(uint32_t ip) {
    struct neighbor *e = entry(ip, true);
    if (e->ready && tick < e->expires) {
        return e->mac;
    }
    if (tick >= e->retry) {
        e->ready = false;
        e->retry = tick + SECOND;
        e->expires = tick + 3 * SECOND;
        arp(ip, 0);
    }
    return 0;
}

static bool ip_input(const uint8_t *p, unsigned n);

int ip_send(uint32_t dst, uint8_t type, const uint8_t *payload, unsigned n) {
    if (n > IP_DATA_MAX) {
        return -SCENE_EMSGSIZE;
    }
    const uint8_t *mac = broadcast;
    if (dst != BROADCAST && dst != network.address) {
        if (!network.address || !host_address(dst)) {
            return -SCENE_ENETDOWN;
        }
        const uint32_t hop = local(dst) ? dst : network.gateway;
        if (!hop) {
            return -SCENE_ENETUNREACH;
        }
        mac = resolve(hop);
        if (!mac) {
            return -SCENE_EAGAIN;
        }
    }
    uint8_t packet[1500] = {0x45};
    put16(packet + 2, (uint16_t)(IP_HEADER + n));
    put16(packet + 4, ++identifier);
    put16(packet + 6, 0x4000);
    packet[8] = 64;
    packet[9] = type;
    put32(packet + 12, network.address);
    put32(packet + 16, dst);
    put16(packet + 10, checksum(packet, IP_HEADER, 0));
    memcpy(packet + IP_HEADER, payload, n);
    if (dst == network.address && dst) {
        if (type == 6) {
            return tcp_local(payload, n);
        }
        return ip_input(packet, IP_HEADER + n) ? 0 : -SCENE_EIO;
    }
    return send_frame(mac, 0x0800, packet, n + IP_HEADER);
}

int datagram(uint16_t src, uint32_t dst, uint16_t port, const uint8_t *payload, unsigned n) {
    if (n > NET_UDP_MAX) {
        return -SCENE_EMSGSIZE;
    }
    uint8_t packet[IP_DATA_MAX];
    const unsigned length = n + 8;
    put16(packet, src);
    put16(packet + 2, port);
    put16(packet + 4, (uint16_t)length);
    put16(packet + 6, 0);
    memcpy(packet + 8, payload, n);
    const uint16_t sum = checksum(packet, length, pseudo(network.address, dst, 17, length));
    put16(packet + 6, sum ? sum : UINT16_MAX);
    return ip_send(dst, 17, packet, length);
}

void echo_step(void) {
    for (unsigned i = 0; i < 4; ++i) {
        if (replies[i].expires && (tick >= replies[i].expires ||
            ip_send(replies[i].target, 1, replies[i].data, replies[i].length) != -SCENE_EAGAIN)) {
            replies[i].expires = 0;
        }
    }
}

static void echo_reply(uint32_t src, const uint8_t *p, unsigned n) {
    uint8_t response[IP_DATA_MAX];
    memcpy(response, p, n);
    response[0] = 0;
    put16(response + 2, 0);
    put16(response + 2, checksum(response, n, 0));
    if (ip_send(src, 1, response, n) != -SCENE_EAGAIN) {
        return;
    }
    for (unsigned i = 0; i < 4; ++i) {
        if (replies[i].expires <= tick) {
            replies[i].expires = tick + 3 * SECOND;
            replies[i].target = src;
            replies[i].length = n;
            memcpy(replies[i].data, response, n);
            return;
        }
    }
    ++network.overflows;
}

static bool ip_input(const uint8_t *p, unsigned n) {
    if (n < IP_HEADER || p[0] != 0x45 || get16(p + 2) < IP_HEADER || get16(p + 2) > n ||
        !p[8] || (get16(p + 6) & 0xbfffU) || checksum(p, IP_HEADER, 0)) {
        return false;
    }
    const uint32_t src = get32(p + 12), dst = get32(p + 16);
    const uint8_t type = p[9];
    n = get16(p + 2) - IP_HEADER;
    p += IP_HEADER;
    if (!unicast(src)) {
        return false;
    }
    const bool mine = network.address && dst == network.address;
    if (type == 17) {
        if (n < 8 || get16(p + 4) != n ||
            (get16(p + 6) && checksum(p, n, pseudo(src, dst, type, n)))) {
            return false;
        }
        const uint16_t port = get16(p), dest = get16(p + 2);
        if (port == 67 && dest == 68) {
            dhcp_input(p + 8, n - 8, src, dst);
        } else if (mine && host_address(src)) {
            udp_input(src, port, dest, p + 8, n - 8);
        }
    } else if (mine && type == 6 && host_address(src)) {
        return tcp_input(src, p, n);
    } else if (mine && type == 1 && host_address(src)) {
        if (n < 8 || checksum(p, n, 0)) {
            return false;
        }
        if (p[0] == 0 && !p[1]) {
            echo_input(src, p, n);
        } else if (p[0] == 8 && !p[1]) {
            echo_reply(src, p, n);
        }
    }
    return true;
}

void ethernet_input(const uint8_t *p, unsigned n) {
    const uint8_t zero[6] = {0};
    if (n < ETH_HEADER || n > SCENE_FRAME_MAX || (p[6] & 1U) ||
        !memcmp(p + 6, zero, 6) || !memcmp(p + 6, network.nic.mac, 6) ||
        (memcmp(p, network.nic.mac, 6) && memcmp(p, broadcast, 6))) {
        ++network.invalid;
        return;
    }
    const uint16_t type = get16(p + 12);
    const uint8_t *payload = p + ETH_HEADER;
    const unsigned size = n - ETH_HEADER;
    if (type == 0x0800 && network.address && size >= IP_HEADER &&
        (get32(payload + 12) == network.address ||
         (get32(payload + 16) == network.address && !memcmp(p, broadcast, 6)))) {
        ++network.invalid;
        return;
    }
    if ((type == 0x0800 && !ip_input(payload, size)) ||
        (type == 0x0806 && !arp_input(p + 6, payload, size))) {
        ++network.invalid;
    }
}
