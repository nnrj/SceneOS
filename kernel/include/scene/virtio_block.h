#ifndef SCENE_VIRTIO_BLOCK_H
#define SCENE_VIRTIO_BLOCK_H

#include <scene/block.h>

/* Boot-time selection by exact device ID. All I/O uses a private DMA page. */
enum scene_block_result scene_virtio_block_probe(const char *serial, struct scene_block_device *out);
bool scene_virtio_block_close(struct scene_block_device *device);
uint64_t scene_virtio_block_interrupts(void);

#endif
