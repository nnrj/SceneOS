#ifndef SCENE_BLOCK_H
#define SCENE_BLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SCENE_BLOCK_SIZE 512U
#define SCENE_BLOCK_BATCH 8U

enum scene_block_result {
    SCENE_BLOCK_OK,
    SCENE_BLOCK_INVALID,
    SCENE_BLOCK_RANGE,
    SCENE_BLOCK_READ_ONLY,
    SCENE_BLOCK_ABSENT,
    SCENE_BLOCK_TIMEOUT,
    SCENE_BLOCK_IO
};

/* Immutable device description. Driver callbacks own the controller for one
 * synchronous command. The caller owns all buffers through return. */
struct scene_block_device {
    uint64_t blocks;
    void *context;
    enum scene_block_result (*read)(void *context, uint64_t lba, uint8_t *data);
    enum scene_block_result (*write)(void *context, uint64_t lba, const uint8_t *data);
    enum scene_block_result (*flush)(void *context);
};

/* Bootstrap starts one controller owner after mounting and enabling
 * preemption. Only bootstrap can use direct I/O outside this interval.
 * Keep the device and buffers live. Stop refuses pending I/O. */
bool scene_block_start(const struct scene_block_device *device);
bool scene_block_stop(const struct scene_block_device *device);
bool scene_block_active(void);
bool scene_block_attached(const struct scene_block_device *device);

enum scene_block_result scene_block_read(const struct scene_block_device *device,
    uint64_t lba, size_t count, void *data);
enum scene_block_result scene_block_write(const struct scene_block_device *device,
    uint64_t lba, size_t count, const void *data);
enum scene_block_result scene_block_flush(const struct scene_block_device *device);

#endif
