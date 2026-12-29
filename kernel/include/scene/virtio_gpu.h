#ifndef SCENE_VIRTIO_GPU_H
#define SCENE_VIRTIO_GPU_H

#include <scene/abi.h>
#include <scene/boot.h>

/* The single display owner writes the kernel DMA surface before present.
 * All row workers must join before submitting a transfer or stopping. */
const struct scene_framebuffer *scene_virtio_gpu_start(void);
bool scene_virtio_gpu_present(const struct scene_blit *area);
void scene_virtio_gpu_stop(void);

#endif
