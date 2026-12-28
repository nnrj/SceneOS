#include "fat_transaction.h"

#include <scene/abi.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/memory.h>

/* The project formatter reserves 32 sectors, with boot/FSInfo at 0,1,6,7.
 * Sector 8 describes a committed reclamation cursor and, while a batch is
 * in flight, the old images in sectors 9..31. All fields are little endian. */
#define HEADER 8U
#define SLOTS 23U
#define SECTOR SCENE_BLOCK_SIZE

struct record {
    char magic[8];
    uint32_t count;
    uint32_t pending;
    uint32_t remaining;
    uint32_t crc;
    uint32_t target[SLOTS];
    uint32_t checksum[SLOTS];
    uint8_t reserved[SECTOR - 24U - 8U * SLOTS];
};
_Static_assert(sizeof(struct record) == SECTOR, "FAT undo record size");

struct change {
    uint8_t before[SECTOR];
    uint8_t after[SECTOR];
};

struct fat_transaction {
    struct record undo;
    uint32_t next_free;
    struct change slot[SLOTS];
};

static uint32_t crc32(const void *data) {
    const uint8_t *p = data;
    uint32_t value = UINT32_MAX;
    for (size_t i = 0; i < SECTOR; ++i) {
        value ^= p[i];
        for (size_t bit = 0; bit < 8U; ++bit) {
            value = (value >> 1U) ^ ((value & 1U) != 0 ? 0xedb88320U : 0U);
        }
    }
    return ~value;
}

static bool read_raw(struct scene_fat32 *fs, uint32_t lba, void *buffer) {
    return scene_block_read(fs->disk, lba, 1, buffer) == SCENE_BLOCK_OK;
}

static bool write_raw(struct scene_fat32 *fs, uint32_t lba, const void *bytes) {
    return scene_block_write(fs->disk, lba, 1, bytes) == SCENE_BLOCK_OK;
}

static bool flush(struct scene_fat32 *fs) {
    return scene_block_flush(fs->disk) == SCENE_BLOCK_OK;
}

static bool publish(struct scene_fat32 *fs, struct record *record) {
    record->crc = 0;
    record->crc = crc32(record);
    return write_raw(fs, HEADER, record) && flush(fs);
}

static bool clean(struct scene_fat32 *fs, uint32_t pending, uint32_t remaining) {
    struct record record = {.pending = pending, .remaining = remaining};
    memcpy(record.magic, "SCNJNL01", sizeof(record.magic));
    return publish(fs, &record);
}

static bool valid_target(const struct scene_fat32 *fs, uint32_t lba) {
    return lba >= fs->fat && lba < fs->data + (fs->limit - 2U);
}

static bool restore(struct scene_fat32 *fs, const struct fat_transaction *tx) {
    const struct record *r = &tx->undo;
    for (size_t i = 0; i < r->count; ++i) {
        if (!write_raw(fs, r->target[i], tx->slot[i].before)) {
            return false;
        }
    }
    return flush(fs) && (!fs->journal || clean(fs, r->pending, r->remaining));
}

static bool replay(struct scene_fat32 *fs, struct fat_transaction *tx) {
    const struct record *r = &tx->undo;
    /* Never start replay until all images, ranges and distinct targets pass. */
    for (size_t i = 0; i < r->count; ++i) {
        if (!valid_target(fs, r->target[i]) ||
            !read_raw(fs, HEADER + 1U + (uint32_t)i, tx->slot[i].before) ||
            crc32(tx->slot[i].before) != r->checksum[i]) {
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            if (r->target[i] == r->target[j]) {
                return false;
            }
        }
    }
    return restore(fs, tx);
}

bool fat_recover(struct scene_fat32 *fs, const uint8_t *boot) {
    static const uint8_t zero[SECTOR];
    struct record record;
    if (memcmp(boot, "\xeb\x58\x90SCENEOS ", 11) != 0 || fs->fat != HEADER + 1U + SLOTS ||
        fs->fat_size != 1024U || fs->root != 2 || fs->disk->blocks != 131072U ||
        fs->data + fs->limit - 2U != fs->disk->blocks ||
        memcmp(boot + 48, "\x01\0\x06\0", 4) != 0 ||
        memcmp(boot + 66, "\x29" "ENCS" "SCENE DATA FAT32   ", 24) != 0 ||
        !read_raw(fs, 6, &record) || memcmp(&record, boot, SECTOR) != 0 ||
        !read_raw(fs, HEADER, &record)) {
        return false;
    }
    fs->journal = true;
    if (memcmp(&record, zero, SECTOR) == 0) {
        /* Only the unmodified, empty reserved area of a previous SceneOS
         * volume can be upgraded. A read-only session never initializes it. */
        for (uint32_t i = HEADER + 1U; i < fs->fat; ++i) {
            if (!read_raw(fs, i, &record) || memcmp(&record, zero, SECTOR) != 0) {
                return false;
            }
        }
        fs->legacy = true;
        return true;
    }
    const uint32_t crc = record.crc;
    record.crc = 0;
    if (memcmp(record.magic, "SCNJNL01", 8) || crc32(&record) != crc ||
        record.count > SLOTS || (record.pending == 0) != (record.remaining == 0) ||
        record.remaining > fs->limit - 2U || (record.pending != 0 &&
            (record.pending < 2U || record.pending == fs->root || record.pending >= fs->limit))) {
        return false;
    }
    fs->pending = record.pending;
    fs->remaining = record.remaining;
    if (record.count == 0) {
        return true;
    }
    struct fat_transaction *tx = scene_heap_allocate(sizeof(*tx), _Alignof(struct fat_transaction));
    if (!tx) {
        return false;
    }
    tx->undo = record;
    const bool ok = replay(fs, tx);
    if (!scene_heap_free(tx)) {
        scene_panic("FAT recovery buffer lost");
    }
    if (ok) {
        scene_log_u64("FAT32 recovered sectors: ", record.count);
    }
    return ok;
}

int fat_begin(struct scene_fat32 *fs) {
    if (fs->transaction || fs->failed) {
        return -SCENE_EIO;
    }
    struct fat_transaction *tx = scene_heap_allocate(sizeof(*tx), _Alignof(struct fat_transaction));
    if (!tx) {
        return -SCENE_ENOMEM;
    }
    tx->undo = (struct record){
        .pending = fs->pending, .remaining = fs->remaining
    };
    memcpy(tx->undo.magic, "SCNJNL01", sizeof(tx->undo.magic));
    tx->next_free = fs->next_free;
    fs->transaction = tx;
    return 0;
}

bool fat_room(const struct scene_fat32 *fs, size_t count) {
    return fs->transaction && count <= SLOTS - fs->transaction->undo.count;
}

bool fat_read(struct scene_fat32 *fs, uint32_t lba, uint8_t *bytes) {
    if (fs->failed || !valid_target(fs, lba)) {
        return false;
    }
    const struct fat_transaction *tx = fs->transaction;
    if (tx) {
        for (size_t i = 0; i < tx->undo.count; ++i) {
            if (tx->undo.target[i] == lba) {
                memcpy(bytes, tx->slot[i].after, SECTOR);
                return true;
            }
        }
    }
    return read_raw(fs, lba, bytes);
}

bool fat_write(struct scene_fat32 *fs, uint32_t lba, const uint8_t *bytes) {
    struct fat_transaction *tx = fs->transaction;
    if (!tx || fs->failed || !valid_target(fs, lba)) {
        return false;
    }
    size_t i = 0;
    while (i < tx->undo.count && tx->undo.target[i] != lba) {
        ++i;
    }
    if (i == tx->undo.count) {
        if (!fat_room(fs, 1) || !read_raw(fs, lba, tx->slot[i].before)) {
            return false;
        }
        tx->undo.target[i] = lba;
        ++tx->undo.count;
    }
    memcpy(tx->slot[i].after, bytes, SECTOR);
    return true;
}

static bool prepare(struct scene_fat32 *fs, struct fat_transaction *tx) {
    if (fs->legacy) {
        if (!clean(fs, 0, 0)) {
            fs->failed = true;
            return false;
        }
        fs->legacy = false;
    }
    for (uint32_t i = 0; i < tx->undo.count; ++i) {
        tx->undo.checksum[i] = crc32(tx->slot[i].before);
        if (!write_raw(fs, HEADER + 1U + i, tx->slot[i].before)) {
            return false;
        }
    }
    if (!flush(fs)) {
        return false;
    }
    if (!publish(fs, &tx->undo)) {
        fs->failed = !clean(fs, tx->undo.pending, tx->undo.remaining);
        return false;
    }
    return true;
}

static bool commit(struct scene_fat32 *fs, struct fat_transaction *tx) {
    if (fs->journal && !prepare(fs, tx)) {
        return false;
    }
    size_t i = 0;
    while (i < tx->undo.count && write_raw(fs, tx->undo.target[i], tx->slot[i].after)) {
        ++i;
    }
    if (i != tx->undo.count || !flush(fs)) {
        fs->failed = !restore(fs, tx);
        return false;
    }
    /* A failed final flush may still have committed. Never overwrite the
     * home sectors again until a remount resolves the durable header. */
    if (fs->journal && !clean(fs, fs->pending, fs->remaining)) {
        fs->failed = true;
        return false;
    }
    return true;
}

int fat_end(struct scene_fat32 *fs, int error) {
    struct fat_transaction *tx = fs->transaction;
    if (error == 0 && tx->undo.count != 0) {
        if (commit(fs, tx)) {
            if (fs->revision <= INT64_MAX) {
                ++fs->revision;
            }
        } else {
            error = -SCENE_EIO;
        }
    }
    if (error != 0) {
        fs->pending = tx->undo.pending;
        fs->remaining = tx->undo.remaining;
        fs->next_free = tx->next_free;
    }
    fs->transaction = 0;
    if (!scene_heap_free(tx)) {
        scene_panic("FAT transaction buffer lost");
    }
    return error;
}
