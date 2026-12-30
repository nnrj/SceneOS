#ifndef SCENE_VIRTIO_GPU_H
#define SCENE_VIRTIO_GPU_H

#include <scene/abi.h>
#include <scene/boot.h>

/* The single display owner writes the kernel DMA surface before present.
 * All row workers must join before submitting a transfer or stopping. */
const struct scene_framebuffer *scene_virtio_gpu_start(const struct scene_framebuffer *output);
/* The driver may reuse a single staging surface only after the previous
 * upload has retired. On reset it restarts from the first layer. */
typedef int64_t (*scene_gpu_stage)(struct scene_blit area);
int64_t scene_virtio_gpu_present(const struct scene_blit *layers, uint32_t count,
    uint32_t width, uint32_t height, scene_gpu_stage stage);
void scene_virtio_gpu_stop(void);

#endif
