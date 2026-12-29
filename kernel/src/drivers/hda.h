#ifndef SCENE_HDA_H
#define SCENE_HDA_H

#include <scene/pci_driver.h>
#include <scene/thread.h>

#define HDA_FRAMES 1024U
#define HDA_PERIODS 16U
#define HDA_RING_FRAMES (HDA_FRAMES * HDA_PERIODS)

struct scene_pcm {
    int16_t left, right;
};

struct hda {
    scene_pci_handle owner;
    struct scene_dma_buffer dma;
    volatile uint8_t *regs;
    volatile uint8_t *stream;
    unsigned index, codec, converter, pin;
    bool msi, master;
    uint32_t error;
    uint64_t interrupts;
    struct scene_wait_queue changed;
    struct scene_pcm *samples;
};

bool hda_open(struct hda *h);
bool hda_close(struct hda *h);
bool hda_start(struct hda *h);
bool hda_stop(struct hda *h);
bool hda_position(struct hda *h, uint32_t *position);

#endif
