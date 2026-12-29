#include "../network/stack.h"

struct net_info network;
uint64_t tick;

int main(void) {
    if (getppid() || service_pid(SCENE_SERVICE_NETWORK) != getpid()) {
        return 1;
    }
    if (scene_set_affinity(1) || device(SCENE_NIC_INFO, &network.nic, sizeof(network.nic))) {
        return 2;
    }
    tick = clock_ns();
    dhcp_reset();
    puts("netd IPv4 service ready");
    for (;;) {
        const bool link = network.nic.link != 0;
        if (device(SCENE_NIC_INFO, &network.nic, sizeof(network.nic))) {
            return 3;
        }
        tick = clock_ns();
        if (link != (network.nic.link != 0)) {
            dhcp_reset();
        }
        dhcp_step();
        unsigned budget = 32;
        while (budget) {
            uint8_t frame[SCENE_FRAME_MAX];
            const int n = device(SCENE_NIC_RECEIVE, frame, sizeof(frame));
            if (n == -SCENE_EAGAIN) {
                break;
            }
            if (n < 0) {
                return 4;
            }
            --budget;
            if (network.nic.link) {
                ethernet_input(frame, (unsigned)n);
            }
        }
        echo_step();
        service_step();
        for (unsigned i = 0; i < 8; ++i) {
            struct scene_request r;
            const uint64_t deadline = budget && !i ? tick + SECOND / 200 : 0;
            const int n = request_next(&r, deadline);
            if (n == -SCENE_EAGAIN || n == -SCENE_ETIMEDOUT || n == -SCENE_ECANCELED) {
                break;
            }
            if (n < 0) {
                return 5;
            }
            tick = clock_ns();
#if defined(SCENEOS_NETWORK_SELF_TEST)
            if (r.size == 4 && !memcmp(r.bytes, "STOP", 4)) {
                return request_reply(r.token, r.bytes, 4) == 4 ? 0 : 6;
            }
#endif
            service_call(&r);
        }
        if (!budget) {
            (void)scene_call(SCENE_SYS_YIELD, 0, 0, 0, 0);
        }
    }
}
