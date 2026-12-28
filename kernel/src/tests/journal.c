#include "block.h"

#include <scene/abi.h>
#include <scene/fat32.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/memory.h>

/* The first FAT sector in each mirror and the first 6 data sectors are
 * enough for these tests. Everything else outside the reserved area fails. */
#define SECTOR SCENE_BLOCK_SIZE
#define FAT 32U
#define ROOT 2080U
#define HEADER 8U
#define INDEX_DATA 34U
#define PARENT 2U

static struct sparse {
    uint8_t sectors[40][SECTOR];
} disk, original, damaged;
static uint32_t steps, cut;
static bool offline, one_shot;

static uint8_t *locate(uint64_t lba) {
    if (lba <= FAT) {
        return disk.sectors[lba];
    }
    if (lba == FAT + 1024U) {
        return disk.sectors[FAT + 1U];
    }
    if (lba >= ROOT && lba < ROOT + 6U) {
        return disk.sectors[INDEX_DATA + (lba - ROOT)];
    }
    return 0;
}

static enum scene_block_result read_sector(void *ctx, uint64_t lba, uint8_t *data) {
    (void)ctx;
    const uint8_t *p = locate(lba);
    if (!p || offline) {
        return SCENE_BLOCK_IO;
    }
    memcpy(data, p, SECTOR);
    return SCENE_BLOCK_OK;
}

static bool interrupt_io(void) {
    if (offline) {
        return true;
    }
    if (++steps != cut) {
        return false;
    }
    offline = !one_shot;
    return true;
}

static enum scene_block_result write_sector(void *ctx, uint64_t lba, const uint8_t *data) {
    (void)ctx;
    uint8_t *p = locate(lba);
    if (!p || interrupt_io()) {
        return SCENE_BLOCK_IO;
    }
    memcpy(p, data, SECTOR);
    return SCENE_BLOCK_OK;
}

static enum scene_block_result flush(void *ctx) {
    (void)ctx;
    return interrupt_io() ? SCENE_BLOCK_IO : SCENE_BLOCK_OK;
}

static const struct scene_block_device device = {
    .blocks = 131072, .read = read_sector, .write = write_sector, .flush = flush
};

static void reset_device(void) {
    offline = false;
    cut = steps = 0;
    one_shot = false;
}

static bool setup(void) {
    reset_device();
    memset(&disk, 0, sizeof(disk));
    uint8_t *b = locate(0);
    memcpy(b, "\xeb\x58\x90SCENEOS ", 11);
    b[12] = 2;
    b[13] = 1;
    b[14] = 32;
    b[16] = 2;
    b[34] = 2;
    b[37] = 4;
    b[44] = 2;
    b[48] = 1;
    b[50] = 6;
    memcpy(b + 66, "\x29" "ENCS" "SCENE DATA FAT32   ", 24);
    b[510] = 0x55;
    b[511] = 0xaa;
    memcpy(locate(6), b, SECTOR);
    memset(locate(FAT) + 8, 0xff, 4);
    memset(locate(FAT + 1024U) + 8, 0xff, 4);
    struct scene_fat32 fs;
    struct scene_fat_file file;
    if (!scene_fat_mount(&fs, &device) || !fs.legacy ||
        scene_fat_mkdir(&fs, PARENT, "first") || scene_fat_mkdir(&fs, PARENT, "second") ||
        scene_fat_open(&fs, 3, "file", true, true, false, &file) ||
        scene_fat_write(&fs, &file, 0, "hello", 5) != 5) {
        return false;
    }
    memcpy(&original, &disk, sizeof(disk));
    return true;
}

enum operation { MOVE, GROW, REMOVE, TRUNCATE, MAKE };

static int change(struct scene_fat32 *fs, enum operation op) {
    struct scene_fat_info child, info;
    if (scene_fat_lookup(fs, PARENT, "first", &child) ||
        scene_fat_lookup(fs, child.cluster, "file", &info)) {
        return -SCENE_EINVAL;
    }
    switch (op) {
        case MOVE:
            return scene_fat_rename(fs, PARENT, &child, 4, "folder");
        case GROW: {
            uint8_t data[SECTOR];
            memset(data, 'x', sizeof(data));
            return (int)scene_fat_write(fs, &info.file, 5, data, sizeof(data));
        }
        case REMOVE:
            return scene_fat_remove(fs, child.cluster, &info);
        case TRUNCATE:
            return scene_fat_open(fs, child.cluster, "file", true, false, true, &info.file);
        case MAKE:
            return scene_fat_mkdir(fs, child.cluster, "added");
    }
    return -SCENE_EINVAL;
}

static bool matches(const struct sparse *copy) {
    const size_t offset = FAT * SECTOR;
    return memcmp((const uint8_t *)&disk + offset, (const uint8_t *)copy + offset,
        sizeof(disk) - offset) == 0;
}

/* Lose power just before each individual write and flush. The simulated
 * device rejects all further I/O until it is reinitialized. The final
 * flush is allowed to find a clean, already persisted commit on restart. */
static bool every_cut(enum operation op, uint32_t *tested) {
    struct scene_fat32 fs;
    reset_device();
    memcpy(&disk, &original, sizeof(disk));
    if (!scene_fat_mount(&fs, &device) || change(&fs, op) != (op == GROW ? (int)SECTOR : 0) ||
        steps < 8U || steps > 50U) {
        return false;
    }
    const uint32_t total = steps;
    memcpy(&damaged, &disk, sizeof(disk));
    for (uint32_t i = 1; i <= total; ++i) {
        memcpy(&disk, &original, sizeof(disk));
        reset_device();
        cut = i;
        if (!scene_fat_mount(&fs, &device) || change(&fs, op) != -SCENE_EIO || !offline) {
            return false;
        }
        reset_device();
        if (!scene_fat_mount(&fs, &device) || fs.pending || fs.remaining ||
            memcmp(locate(HEADER), original.sectors[HEADER], SECTOR) ||
            !matches(i == total ? &damaged : &original)) {
            scene_log_u64("FAT32 failed cut: ", i);
            return false;
        }
        ++*tested;
    }
    return true;
}

/* Supply intact checksums so that malformed target lists actually reach
 * the range, overlap and count checks. */
static void replace_field(size_t offset, uint32_t value) {
    uint8_t *p = locate(HEADER);
    memcpy(p + offset, &value, sizeof(value));
    memset(p + 20, 0, 4);
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < SECTOR; ++i) {
        crc ^= p[i];
        for (size_t bit = 0; bit < 8U; ++bit) {
            crc = (crc >> 1U) ^ ((crc & 1U) ? 0xedb88320U : 0U);
        }
    }
    crc = ~crc;
    memcpy(p + 20, &crc, sizeof(crc));
}

static bool reject_damage(void) {
    struct scene_fat32 fs;
    reset_device();
    memcpy(&disk, &original, sizeof(disk));
    /* A move stages target, dotdot, source. Fail the third home write. */
    cut = 9;
    if (!scene_fat_mount(&fs, &device) || change(&fs, MOVE) != -SCENE_EIO || !fs.failed) {
        return false;
    }
    reset_device();
    if (change(&fs, MAKE) == 0 || steps != 0) {
        return false;
    }
    memcpy(&damaged, &disk, sizeof(disk));
    for (size_t i = 0; i < 10; ++i) {
        memcpy(&disk, &damaged, sizeof(disk));
        if (i == 0) {
            locate(HEADER)[24] ^= 1U;
        } else if (i == 1) {
            locate(HEADER + 3U)[511] ^= 1U;
        } else if (i == 2) {
            memset(locate(HEADER), 0, SECTOR);
        } else if (i == 3) {
            replace_field(32, 8);
        } else if (i == 4) {
            replace_field(28, ROOT + 2U);
        } else if (i == 5) {
            replace_field(32, 131072U);
        } else if (i == 6) {
            replace_field(8, 24);
        } else if (i == 7) {
            replace_field(12, 3);
        } else if (i == 8) {
            locate(6)[48] = 9;
        } else {
            locate(0)[48] = locate(6)[48] = 8;
        }
        if (scene_fat_mount(&fs, &device) || steps != 0) {
            return false;
        }
    }
    memcpy(&disk, &damaged, sizeof(disk));
    cut = 2;
    if (scene_fat_mount(&fs, &device) || !offline) {
        return false;
    }
    reset_device();
    if (!scene_fat_mount(&fs, &device) || !matches(&original)) {
        return false;
    }
    /* A transient failure must also restore the old state without a reboot. */
    for (uint32_t i = 7; i <= 10; ++i) {
        reset_device();
        cut = i;
        one_shot = true;
        if (change(&fs, MOVE) != -SCENE_EIO || fs.failed || !matches(&original)) {
            return false;
        }
    }
    return true;
}

bool scene_journal_self_test(void) {
    const size_t baseline = scene_heap_allocated_bytes();
    uint32_t tested = 0;
    if (!setup() || !every_cut(MOVE, &tested) || !every_cut(GROW, &tested) ||
        !every_cut(REMOVE, &tested) || !every_cut(TRUNCATE, &tested) ||
        !every_cut(MAKE, &tested) || !reject_damage() || scene_heap_allocated_bytes() != baseline) {
        return false;
    }
    scene_log_u64("FAT32 write/flush cuts checked: ", tested);
    return true;
}
