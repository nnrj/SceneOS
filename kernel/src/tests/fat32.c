#include "block.h"

#include <scene/abi.h>
#include <scene/fat32.h>
#include <scene/memory.h>

/* Small backing store for exercising allocation failures without filling the
 * guest's data disk. Sectors 1/2 are mirrors, 3/4/5 are clusters 2/3/4. */
static uint8_t sectors[6][SCENE_BLOCK_SIZE];
static uint8_t before[6][SCENE_BLOCK_SIZE];
static uint64_t fail_write;

static enum scene_block_result read_test(void *ctx, uint64_t lba, uint8_t *data) {
    (void)ctx;
    memcpy(data, sectors[lba], SCENE_BLOCK_SIZE);
    return SCENE_BLOCK_OK;
}

static enum scene_block_result write_test(void *ctx, uint64_t lba, const uint8_t *data) {
    (void)ctx;
    if (lba == fail_write) {
        fail_write = 0;
        return SCENE_BLOCK_IO;
    }
    memcpy(sectors[lba], data, SCENE_BLOCK_SIZE);
    return SCENE_BLOCK_OK;
}

static enum scene_block_result flush_test(void *ctx) {
    (void)ctx;
    return SCENE_BLOCK_OK;
}

static const struct scene_block_device device = {
    .blocks = 6, .read = read_test, .write = write_test, .flush = flush_test
};

bool scene_fat_self_test(void) {
    struct scene_fat32 fs = {
        .disk = &device, .fat = 1, .fat_size = 1, .data = 3,
        .limit = 5, .root = 2, .next_free = 2
    };
    memset(sectors, 0, sizeof(sectors));
    memset(sectors[1] + 8, 0xff, 4);
    memset(sectors[2] + 8, 0xff, 4);
    fail_write = 4;
    if (scene_fat_mkdir(&fs, 2, "failed") != -SCENE_EIO || sectors[3][0] != 0 ||
        sectors[1][12] != 0 || sectors[2][12] != 0) {
        return false;
    }
    fail_write = 0;
    fs.next_free = 3;
    struct scene_fat_info child;
    if (scene_fat_mkdir(&fs, 2, "child") ||
        scene_fat_lookup(&fs, 2, "child", &child) || !child.directory || child.cluster != 3) {
        return false;
    }
    /* Fill the parent. A new folder needs its own cluster plus a new
     * directory sector. Only the first allocation can succeed. */
    for (size_t i = 1; i < 16; ++i) {
        uint8_t *entry = sectors[3] + i * 32;
        memset(entry, ' ', 11);
        entry[0] = (uint8_t)('A' + i);
        entry[11] = 0x20;
    }
    memcpy(before, sectors, sizeof(before));
    if (scene_fat_mkdir(&fs, 2, "other") != -SCENE_ENOSPC ||
        memcmp(before, sectors, 5U * SCENE_BLOCK_SIZE) != 0 ||
        sectors[1][16] != 0 || sectors[2][16] != 0) {
        return false;
    }
    sectors[4][32 + 26] = 3;
    struct scene_fat_info invalid;
    if (scene_fat_lookup(&fs, 2, "child", &invalid) != -SCENE_EIO ||
        scene_fat_remove(&fs, 2, &child) != -SCENE_EIO) {
        return false;
    }
    sectors[4][32 + 26] = 0;
    sectors[2][12] = 4;
    if (scene_fat_lookup(&fs, 2, "child", &invalid) != -SCENE_EIO ||
        scene_fat_remove(&fs, 2, &child) != -SCENE_EIO) {
        return false;
    }
    sectors[2][12] = 0xff;
    if (memcmp(before, sectors, 5U * SCENE_BLOCK_SIZE) != 0 ||
        scene_fat_remove(&fs, 2, &child) || sectors[3][0] != 0xe5U ||
        sectors[1][12] != 0 || sectors[2][12] != 0) {
        return false;
    }
    /* Reject a directory whose FAT points back to itself. */
    memset(sectors[1] + 8, 0, 4);
    sectors[1][8] = 2;
    memcpy(sectors[2], sectors[1], SCENE_BLOCK_SIZE);
    char name[13];
    return scene_fat_list(&fs, 2, 0, name, sizeof(name), true) == -SCENE_EIO;
}
