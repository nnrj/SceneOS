#include <scene/block.h>
#include <scene/log.h>
#include <scene/thread.h>

static enum scene_block_result transfer(const struct scene_block_device *device,
    uint64_t lba, size_t count, uint8_t *out, const uint8_t *in) {
    if (device == 0 || device->read == 0 || (out == 0 && in == 0) ||
        count == 0 || count > SCENE_BLOCK_BATCH) {
        return SCENE_BLOCK_INVALID;
    }
    if (lba >= device->blocks || count > device->blocks - lba) {
        return SCENE_BLOCK_RANGE;
    }
    if (in != 0 && device->write == 0) {
        return SCENE_BLOCK_READ_ONLY;
    }
    if (!scene_thread_preempt_disable()) {
        return SCENE_BLOCK_INVALID;
    }
    enum scene_block_result result = SCENE_BLOCK_OK;
    for (size_t i = 0; i < count && result == SCENE_BLOCK_OK; ++i) {
        const size_t offset = i * SCENE_BLOCK_SIZE;
        result = in != 0 ? device->write(device->context, lba + i, in + offset)
                         : device->read(device->context, lba + i, out + offset);
        if (result != SCENE_BLOCK_OK) {
            scene_log_u64(in != 0 ? "Block write failed at LBA: " : "Block read failed at LBA: ",
                lba + i);
            scene_log_u64("Block device error: ", result);
        }
    }
    (void)scene_thread_preempt_enable();
    return result;
}

enum scene_block_result scene_block_read(const struct scene_block_device *device,
    uint64_t lba, size_t count, void *data) {
    return transfer(device, lba, count, data, 0);
}

enum scene_block_result scene_block_write(const struct scene_block_device *device,
    uint64_t lba, size_t count, const void *data) {
    return transfer(device, lba, count, 0, data);
}

enum scene_block_result scene_block_flush(const struct scene_block_device *device) {
    if (device == 0 || device->flush == 0 || !scene_thread_preempt_disable()) {
        return SCENE_BLOCK_INVALID;
    }
    const enum scene_block_result result = device->flush(device->context);
    if (result != SCENE_BLOCK_OK) {
        scene_log_u64("Block flush failed: ", result);
    }
    (void)scene_thread_preempt_enable();
    return result;
}
