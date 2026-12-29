#ifndef SCENE_ETHERNET_H
#define SCENE_ETHERNET_H

#include <scene/abi.h>
#include <scene/pci_driver.h>

/* Driver has exclusive use of its DMA queues. Receive copies a whole frame,
 * 0 when the ring is empty, -EAGAIN for a consumed malformed frame. */
struct ethernet {
    bool (*start)(const struct scene_pci_function *f, uint8_t mac[6]);
    bool (*stop)(void);
    bool (*link)(void);
    int (*receive)(uint8_t *bytes);
    int (*transmit)(const uint8_t *bytes, unsigned size);
    uint64_t (*interrupts)(void);
};

extern const struct ethernet virtio_net;
extern const struct ethernet e1000;

#endif
