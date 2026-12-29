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
static uint32_t steps, cut, mirror_reads;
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
    if (lba == FAT || lba == FAT + 1024U) {
        ++mirror_reads;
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

enum operation { MOVE, GROW, REMOVE, TRUNCATE, MAKE, EXTEND_NAME };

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
        case EXTEND_NAME: {
            char name[256];
            memset(name, 'A', 255);
            name[255] = 0;
            return scene_fat_rename(fs, child.cluster, &info, 4, name);
        }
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
    /* A move stages source, target, dotdot. Fail the third home write. */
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
            replace_field(28, ROOT);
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

/* The 21 slots start at slot 13 of cluster 4. Cluster 5 backs another
 * file and the two extension clusters are allocated in reverse order. */
static bool fragmented_names(void) {
    reset_device();
    memcpy(&disk, &original, sizeof(disk));
    struct scene_fat32 fs;
    struct scene_fat_file file;
    if (!scene_fat_mount(&fs, &device)) {
        return false;
    }
    for (uint8_t i = 0; i < 11U; ++i) {
        char s[] = "A";
        s[0] = (char)('A' + i);
        if (scene_fat_open(&fs, 4, s, true, true, false, &file)) {
            return false;
        }
    }
    /* Leave cluster 6 available as the second extension. */
    fs.next_free = 7;
    fs.limit = 8;
    char name[256];
    memset(name, 'X', 255);
    name[255] = 0;
    struct scene_fat_info info;
    if (scene_fat_open(&fs, 4, name, true, true, false, &file) ||
        file.parts != 20 || file.start != 4 || file.begin != 13U * 32U ||
        file.sector != ROOT + 4U || file.offset != 32U || locate(FAT)[16] != 7 ||
        locate(FAT)[28] != 6 || scene_fat_lookup(&fs, 4, name, &info) ||
        scene_fat_remove(&fs, 4, &info) || scene_fat_lookup(&fs, 4, name, &info) != -SCENE_ENOENT ||
        scene_fat_open(&fs, 4, name, true, true, false, &file) ||
        file.sector != ROOT + 4U || file.offset != 32U || memcmp(locate(ROOT + 3U), "hello", 5)) {
        return false;
    }
    return true;
}

/* Force the order 5 -> 7 -> 6. The last successful transfer is reusable
 * only within the same revision. The VFS may have another writer open. */
static bool file_cursors(void) {
    reset_device();
    memcpy(&disk, &original, sizeof(disk));
    struct scene_fat32 fs;
    struct scene_fat_file file, other;
    uint8_t bytes[SECTOR * 3];
    memset(bytes, 'a', SECTOR);
    memset(bytes + SECTOR, 'b', SECTOR);
    memset(bytes + 2U * SECTOR, 'c', SECTOR);
    if (!scene_fat_mount(&fs, &device) || scene_fat_open(&fs, 3, "file", true, false, false, &file) ||
        scene_fat_write(&fs, &file, 0, bytes, SECTOR) != SECTOR) {
        return false;
    }
    fs.limit = 8;
    fs.next_free = 7;
    /* Fail a home write after staging the extension. */
    reset_device();
    cut = 9;
    one_shot = true;
    if (scene_fat_write(&fs, &file, SECTOR, bytes + SECTOR, 2U * SECTOR) != -SCENE_EIO ||
        fs.failed || file.cursor.cluster != 5 || file.cursor.index ||
        scene_fat_size(&fs, &file) != SECTOR || fs.next_free != 7) {
        return false;
    }
    reset_device();
    if (scene_fat_write(&fs, &file, SECTOR, bytes + SECTOR, 2U * SECTOR) != 2U * SECTOR ||
        file.cursor.cluster != 6 || file.cursor.index != 2 || locate(FAT)[20] != 7 ||
        locate(FAT)[28] != 6) {
        return false;
    }
    mirror_reads = 0;
    if (scene_fat_read(&fs, &file, SECTOR - 1U, bytes, SECTOR + 2U) != SECTOR + 2U ||
        bytes[0] != 'a' || bytes[1] != 'b' || bytes[SECTOR + 1U] != 'c' || mirror_reads != 2 ||
        scene_fat_read(&fs, &file, SECTOR * 2U + 1U, bytes, 1) != 1 ||
        bytes[0] != 'c' || mirror_reads != 2) {
        return false;
    }
    /* A mismatch on the second link must be noticed within a cached pair. */
    locate(FAT + 1024U)[28] ^= 1U;
    if (scene_fat_read(&fs, &file, 0, bytes, sizeof(bytes)) != -SCENE_EIO) {
        return false;
    }
    locate(FAT + 1024U)[28] ^= 1U;
    if (scene_fat_open(&fs, 3, "file", true, false, true, &other)) {
        return false;
    }
    fs.next_free = 6;
    memset(bytes, 'z', sizeof(bytes));
    if (scene_fat_write(&fs, &other, 0, bytes, sizeof(bytes)) != sizeof(bytes) ||
        other.cursor.cluster != 5 || file.cursor.cluster != 6 ||
        scene_fat_write(&fs, &file, 2U * SECTOR, "Y", 1) != 1 ||
        scene_fat_read(&fs, &other, 0, bytes, sizeof(bytes)) != sizeof(bytes) ||
        bytes[0] != 'z' || bytes[2U * SECTOR] != 'Y') {
        return false;
    }
    /* Do not reuse hints when the mount revision can no longer advance. */
    fs.revision = (uint64_t)INT64_MAX + 1U;
    mirror_reads = 0;
    for (unsigned i = 0; i < 2; ++i) {
        if (scene_fat_read(&fs, &file, 2U * SECTOR, bytes, 1) != 1 || bytes[0] != 'Y') {
            return false;
        }
    }
    return mirror_reads == 4;
}

static bool malformed_names(void) {
    reset_device();
    memcpy(&disk, &original, sizeof(disk));
    struct scene_fat32 fs;
    struct scene_fat_info info;
    const char *name = "abcdefghijkl🚀.txt";
    if (!scene_fat_mount(&fs, &device) || scene_fat_mkdir(&fs, PARENT, name) ||
        scene_fat_lookup(&fs, PARENT, name, &info) || info.file.parts != 2) {
        return false;
    }
    /* First record holds the low surrogate, second holds its high half.
     * Check missing order, nonzero reserved fields, padding, premature
     * terminator, broken pair, checksum and an orphan followed by deletion. */
    static const struct {
        uint8_t offset;
        uint8_t value;
    } faults[] = {
        {0, 2}, {0, 0x40}, {0, 0x55}, {32, 2}, {32, 0x41}, {12, 1},
        {26, 1}, {14, 1}, {16, 0}, {2, 0}, {63, 0}, {64, 0xe5}, {64, 0}
    };
    memcpy(&damaged, &disk, sizeof(disk));
    for (size_t i = 0; i <= sizeof(faults) / sizeof(faults[0]); ++i) {
        memcpy(&disk, &damaged, sizeof(disk));
        uint8_t *first = locate(ROOT) + 64;
        if (i < sizeof(faults) / sizeof(faults[0])) {
            if (first[faults[i].offset] == faults[i].value) {
                return false;
            }
            first[faults[i].offset] = faults[i].value;
        } else {
            first[13] ^= 1U;
            first[45] ^= 1U;
        }
        reset_device();
        char result[SCENE_FILENAME_CAP];
        if (scene_fat_lookup(&fs, PARENT, "abcdef~1.txt", &info) != -SCENE_EIO ||
            scene_fat_list(&fs, PARENT, 2, result, sizeof(result), false) != -SCENE_EIO ||
            scene_fat_mkdir(&fs, PARENT, "other") != -SCENE_EIO || steps) {
            scene_log_u64("Invalid long name missed: ", i);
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
        !every_cut(MAKE, &tested) || !every_cut(EXTEND_NAME, &tested) ||
        !reject_damage() || !malformed_names() || !fragmented_names() || !file_cursors() ||
        scene_heap_allocated_bytes() != baseline) {
        return false;
    }
    scene_log_u64("FAT32 write/flush cuts checked: ", tested);
    scene_log_line("VFAT invalid sequences and interrupted long rename: verified");
    scene_log_line("VFAT fragmented three-sector reuse: verified");
    scene_log_line("FAT32 file cursor, mirror checks, rollback and truncation: verified");
    return true;
}
