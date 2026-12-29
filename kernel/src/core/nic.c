#include <scene/nic.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/thread.h>

#include "thread_internal.h"
#include "ipc_internal.h"
#include "../drivers/ethernet.h"

static const struct ethernet *driver;
static scene_pid owner;
static struct scene_nic_info info;
/* Hold a consumed frame for retry if copy-out fails. */
static uint8_t frame[SCENE_FRAME_MAX];
static unsigned held;
static bool failed;

bool scene_nic_stop(void) {
    if (!scene_thread_bootstrap() || !driver) {
        return false;
    }
    owner = 0;
    if (!driver->stop()) {
        scene_log_line("Network DMA retained after failed shutdown");
        return false;
    }
    held = 0;
    failed = false;
    driver = 0;
    return true;
}

bool scene_nic_start(unsigned kind) {
    if (!scene_thread_bootstrap() || driver || (kind != SCENE_NET_VIRTIO && kind != SCENE_NET_E1000)) {
        return false;
    }
    const uint16_t vendor = kind == SCENE_NET_VIRTIO ? 0x1af4 : 0x8086;
    const uint16_t device = kind == SCENE_NET_VIRTIO ? 0x1041 : 0x100e;
    for (size_t i = 0; i < scene_pci_count(); ++i) {
        const struct scene_pci_function *f = scene_pci_at(i);
        if (f->vendor != vendor || f->device != device || f->class_code != 2 || f->subclass) {
            continue;
        }
        info = (struct scene_nic_info){.kind = (uint8_t)kind};
        driver = kind == SCENE_NET_VIRTIO ? &virtio_net : &e1000;
        const uint8_t zero[6] = {0};
        if (driver->start(f, info.mac) && !(info.mac[0] & 1U) && memcmp(info.mac, zero, 6)) {
            return true;
        }
        (void)scene_nic_stop();
        break;
    }
    return false;
}

void scene_nic_publish(scene_pid service) {
    if (scene_thread_bootstrap() && driver && !owner && service) {
        owner = service;
    }
}

static int receive(uintptr_t address) {
    /* Bound work even when a peer sends only discarded frames. */
    for (unsigned attempts = 0; !held && attempts < 32; ++attempts) {
        const int count = driver->receive(frame);
        if (!count) {
            return -SCENE_EAGAIN;
        }
        if (count == -SCENE_EAGAIN) {
            ++info.drops;
            continue;
        }
        if (count < 14 || count > (int)SCENE_FRAME_MAX) {
            return -SCENE_EIO;
        }
        held = (unsigned)count;
    }
    if (!held) {
        return -SCENE_EAGAIN;
    }
    if (!scene_space_write(scene_space_current(), address, frame, held)) {
        return -SCENE_EFAULT;
    }
    ++info.received;
    const int result = (int)held;
    held = 0;
    return result;
}

static int transmit(uintptr_t address, unsigned count) {
    uint8_t bytes[SCENE_FRAME_MAX] = {0};
    if (!scene_space_read(scene_space_current(), address, bytes, count)) {
        return -SCENE_EFAULT;
    }
    if (memcmp(bytes + 6, info.mac, 6)) {
        return -SCENE_EACCES;
    }
    if (!driver->link()) {
        return -SCENE_ENETDOWN;
    }
    const int sent = driver->transmit(bytes, count < 60 ? 60 : count);
    if (sent > 0) {
        ++info.transmitted;
        return (int)count;
    }
    return sent;
}

int64_t scene_nic_call(uint64_t op, uintptr_t address, uint64_t size) {
    if (!owner || scene_process_current() != owner) {
        return -SCENE_EACCES;
    }
    if (!driver || failed) {
        return -SCENE_ENODEV;
    }
    if (op == SCENE_NIC_ALIVE && !size && address) {
        scene_pid parent;
        const uint64_t flags = scene_condition_lock();
        const bool live = scene_process_mailbox(address, &parent) != 0;
        scene_condition_unlock(flags);
        return live ? 1 : 0;
    }
    int result;
    if (op == SCENE_NIC_INFO && size == sizeof(info)) {
        info.link = driver->link() ? 1 : 0;
        info.interrupts = driver->interrupts();
        result = scene_space_write(scene_space_current(), address, &info, sizeof(info)) ?
            0 : -SCENE_EFAULT;
    } else if (op == SCENE_NIC_RECEIVE && size == SCENE_FRAME_MAX) {
        result = receive(address);
    } else if (op == SCENE_NIC_TRANSMIT && size >= 14 && size <= SCENE_FRAME_MAX) {
        result = transmit(address, (unsigned)size);
    } else {
        return -SCENE_EINVAL;
    }
    if (result == -SCENE_EIO) {
        failed = true;
        scene_log_line("Network queue stopped after device error");
    }
    return result;
}
