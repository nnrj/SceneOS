#include "fat_transaction.h"

#include <scene/abi.h>
#include <scene/log.h>
#include <scene/fat32.h>
#include <scene/memory.h>

#define SECTOR SCENE_BLOCK_SIZE
#define EOC 0x0ffffff8U
#define MASK 0x0fffffffU
#define ENTRIES (SECTOR / 32U)
#define LINKS (SECTOR / 4U)

static uint32_t get16(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1] << 8U);
}

static uint32_t get32(const uint8_t *p) {
    return get16(p) | (get16(p + 2) << 16U);
}

static void put16(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8U);
}

static void put32(uint8_t *p, uint32_t value) {
    put16(p, value);
    put16(p + 2, value >> 16U);
}

static int resume_release(struct scene_fat32 *fs);

static bool valid(const struct scene_fat32 *fs, uint32_t cluster) {
    return cluster >= 2U && cluster < fs->limit;
}

static uint32_t sector(const struct scene_fat32 *fs, uint32_t cluster) {
    return fs->data + (cluster - 2U);
}

/* Check both FAT copies before following a link. Refuse ambiguous chains. */
static bool link_value(struct scene_fat32 *fs, uint32_t cluster, uint32_t *value) {
    uint8_t bytes[SECTOR];
    const uint32_t lba = fs->fat + cluster / LINKS;
    const size_t offset = (cluster % LINKS) * 4U;
    if (!valid(fs, cluster) || !fat_read(fs, lba, bytes)) {
        return false;
    }
    *value = get32(bytes + offset) & MASK;
    return fat_read(fs, lba + fs->fat_size, bytes) &&
        (get32(bytes + offset) & MASK) == *value;
}

static bool set_link(struct scene_fat32 *fs, uint32_t cluster, uint32_t value) {
    uint8_t bytes[SECTOR];
    const uint32_t lba = fs->fat + cluster / LINKS;
    const size_t offset = (cluster % LINKS) * 4U;
    if (!valid(fs, cluster)) {
        return false;
    }
    for (uint32_t i = 0; i < 2U; ++i) {
        const uint32_t copy = lba + i * fs->fat_size;
        if (!fat_read(fs, copy, bytes)) {
            return false;
        }
        put32(bytes + offset, (get32(bytes + offset) & ~MASK) | value);
        if (!fat_write(fs, copy, bytes)) {
            return false;
        }
    }
    return true;
}

bool scene_fat_mount(struct scene_fat32 *fs, const struct scene_block_device *disk) {
    uint8_t bytes[SECTOR];
    if (fs == 0 || disk == 0 || scene_block_read(disk, 0, 1, bytes) != SCENE_BLOCK_OK ||
        get16(bytes + 510) != 0xaa55U || get16(bytes + 11) != SECTOR ||
        bytes[13] != 1 || bytes[16] != 2 || get16(bytes + 17) != 0 ||
        get16(bytes + 19) != 0 || get16(bytes + 22) != 0 ||
        get16(bytes + 40) != 0 || get16(bytes + 42) != 0) {
        return false;
    }
    const uint32_t blocks = get32(bytes + 32);
    const uint32_t reserved = get16(bytes + 14);
    const uint32_t length = get32(bytes + 36);
    const uint64_t start = reserved + 2ULL * length;
    const uint32_t root = get32(bytes + 44);
    if (reserved == 0 || start >= blocks || blocks > disk->blocks ||
        blocks - start < 65525U || blocks - start + 2U > 0x0ffffff0U ||
        blocks - start + 2U > (uint64_t)length * LINKS) {
        return false;
    }
    struct scene_fat32 volume = {
        .disk = disk, .fat = reserved, .fat_size = length, .data = (uint32_t)start,
        .limit = blocks - (uint32_t)start + 2U, .root = root, .next_free = 2
    };
    uint32_t link;
    if (!fat_recover(&volume, bytes) || !link_value(&volume, root, &link) ||
        (link < EOC && (!valid(&volume, link) || link == root))) {
        return false;
    }
    if (volume.remaining != 0) {
        const uint32_t count = volume.remaining;
        if (resume_release(&volume) != 0) {
            return false;
        }
        scene_log_u64("FAT32 resumed cluster release: ", count);
    }
    *fs = volume;
    return true;
}

static int allocate(struct scene_fat32 *fs, uint32_t *result) {
    static const uint8_t zero[SECTOR];
    for (uint32_t i = 2; i < fs->limit; ++i) {
        const uint32_t cluster = fs->next_free;
        if (++fs->next_free == fs->limit) {
            fs->next_free = 2;
        }
        uint32_t value;
        if (!link_value(fs, cluster, &value)) {
            return -SCENE_EIO;
        }
        if (value == 0) {
            if (!fat_write(fs, sector(fs, cluster), zero) || !set_link(fs, cluster, MASK)) {
                return -SCENE_EIO;
            }
            *result = cluster;
            return 0;
        }
    }
    return -SCENE_ENOSPC;
}

static uint32_t first(const uint8_t *entry) {
    return (get16(entry + 20) << 16U) | get16(entry + 26);
}

static void set_first(uint8_t *entry, uint32_t cluster) {
    put16(entry + 20, cluster >> 16U);
    put16(entry + 26, cluster);
}

static bool short_name(const char *name, uint8_t result[11]) {
    size_t n = 0;
    bool extension = false;
    for (size_t i = 0; i < 11U; ++i) {
        result[i] = ' ';
    }
    while (*name != 0) {
        uint8_t c = (uint8_t)*name++;
        if (c == '.') {
            if (extension || n == 0 || *name == 0) {
                return false;
            }
            n = 8;
            extension = true;
            continue;
        }
        if (c >= 'a' && c <= 'z') {
            c = (uint8_t)(c - 'a' + 'A');
        }
        if (n >= (extension ? 11U : 8U) || !((c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
        result[n++] = c;
    }
    return n != 0;
}

static void display_name(const uint8_t *entry, char *name) {
    for (size_t i = 0; i < 11U; ++i) {
        if (entry[i] != ' ') {
            if (i == 8U) {
                *name++ = '.';
            }
            *name++ = (char)entry[i];
        }
    }
    *name = 0;
}

static bool same_name(const uint8_t *a, const uint8_t *b) {
    for (size_t i = 0; i < 11U; ++i) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

#define DIRECTORY_LIMIT (65536U / ENTRIES)
#define ATTR_DIRECTORY 0x10U
#define ATTR_LONG_NAME 0x0fU

static const uint8_t dot[] = ".          ";
static const uint8_t dotdot[] = "..         ";

static void initialize_entry(uint8_t *slot, const uint8_t key[11], bool folder, uint32_t cluster) {
    memset(slot, 0, 32);
    memcpy(slot, key, 11);
    slot[11] = folder ? ATTR_DIRECTORY : 0x20U;
    set_first(slot, cluster);
    put16(slot + 16, 0x21);
    put16(slot + 18, 0x21);
    put16(slot + 24, 0x21);
}

static bool dots_match(struct scene_fat32 *fs, const uint8_t *block, uint32_t self,
        uint32_t parent) {
    const uint8_t *up = block + 32;
    return same_name(block, dot) && same_name(up, dotdot) &&
        (block[11] & 0x18U) == ATTR_DIRECTORY && (up[11] & 0x18U) == ATTR_DIRECTORY &&
        first(block) == self && first(up) == (parent == fs->root ? 0 : parent) &&
        get32(block + 28) == 0 && get32(up + 28) == 0;
}

static int describe(struct scene_fat32 *fs, uint32_t parent, const uint8_t *entry,
        struct scene_fat_file file, bool long_name, struct scene_fat_info *info) {
    const uint32_t cluster = first(entry);
    const uint32_t size = get32(entry + 28);
    const bool folder = (entry[11] & ATTR_DIRECTORY) != 0;
    if (cluster == parent || cluster == fs->root || ((size != 0 || folder)
            ? !valid(fs, cluster) : cluster != 0)) {
        return -SCENE_EIO;
    }
    if (folder) {
        uint32_t link;
        uint8_t block[SECTOR];
        if (size != 0 || !link_value(fs, cluster, &link) ||
            (link < EOC && (!valid(fs, link) || link == cluster || link == parent ||
                link == fs->root)) || !fat_read(fs, sector(fs, cluster), block) ||
            !dots_match(fs, block, cluster, parent)) {
            return -SCENE_EIO;
        }
    }
    *info = (struct scene_fat_info){
        .file = file, .cluster = cluster, .size = size, .directory = folder,
        .read_only = (entry[11] & 1U) != 0, .long_name = long_name
    };
    return 0;
}

int scene_fat_fstat(struct scene_fat32 *fs, uint32_t parent, struct scene_fat_file file,
        struct scene_fat_info *info) {
    uint8_t block[SECTOR];
    if (file.offset >= SECTOR || file.offset % 32U != 0 || !fat_read(fs, file.sector, block)) {
        return -SCENE_EIO;
    }
    const uint8_t *entry = block + file.offset;
    if (entry[0] == 0 || entry[0] == 0xe5U || (entry[11] & 0x18U) != 0) {
        return -SCENE_EIO;
    }
    return describe(fs, parent, entry, file, false, info);
}

struct vacancy {
    struct scene_fat_file slot;
    uint32_t tail;
    uint32_t next_sector;
    bool end;
    bool extend;
};

/* Search and enumeration share the same visibility rules. Remember a deleted
 * slot, but scan to the end before publishing a new name. No allocation on
 * lookup. The 65536-entry limit also bounds damaged directory chains. */
static int scan(struct scene_fat32 *fs, uint32_t parent, const uint8_t *key,
        struct scene_fat_info *info, struct vacancy *empty, size_t index, char *name) {
    uint32_t cluster = parent;
    bool long_name = false;
    for (uint32_t visited = 0; visited < DIRECTORY_LIMIT; ++visited) {
        uint32_t next;
        uint8_t bytes[SECTOR];
        const uint32_t lba = sector(fs, cluster);
        if (!link_value(fs, cluster, &next) ||
            (next < EOC && (!valid(fs, next) || next == cluster || next == parent ||
                next == fs->root)) || !fat_read(fs, lba, bytes)) {
            return -SCENE_EIO;
        }
        for (uint32_t i = 0; i < ENTRIES; ++i) {
            const uint8_t *entry = bytes + i * 32U;
            const struct scene_fat_file file = {lba, i * 32U};
            if (entry[0] == 0 || entry[0] == 0xe5U) {
                if (empty != 0 && empty->slot.sector == 0 && !long_name) {
                    empty->slot = file;
                    empty->end = entry[0] == 0;
                    if (empty->end && i + 1U == ENTRIES && next < EOC) {
                        empty->next_sector = sector(fs, next);
                    }
                }
                if (entry[0] == 0) {
                    return long_name && empty != 0 ? -SCENE_EIO : -SCENE_ENOENT;
                }
                long_name = false;
                continue;
            }
            if (entry[11] == ATTR_LONG_NAME) {
                long_name = true;
                continue;
            }
            if ((entry[11] & 0x08U) == 0 && !same_name(entry, dot) && !same_name(entry, dotdot)) {
                if (key == 0) {
                    if (index-- == 0) {
                        display_name(entry, name);
                        return 0;
                    }
                } else if (same_name(entry, key)) {
                    return describe(fs, parent, entry, file, long_name, info);
                }
            }
            long_name = false;
        }
        if (next >= EOC) {
            if (empty != 0 && empty->slot.sector == 0) {
                if (visited + 1U == DIRECTORY_LIMIT || long_name) {
                    return -SCENE_ENOSPC;
                }
                empty->extend = true;
                empty->tail = cluster;
            }
            return -SCENE_ENOENT;
        }
        cluster = next;
    }
    return -SCENE_EIO;
}

int scene_fat_list(struct scene_fat32 *fs, uint32_t directory, size_t index, char name[13]) {
    return scan(fs, directory, 0, 0, 0, index, name);
}

int scene_fat_lookup(struct scene_fat32 *fs, uint32_t parent, const char *name,
        struct scene_fat_info *info) {
    uint8_t key[11];
    return short_name(name, key) ? scan(fs, parent, key, info, 0, 0, 0) : -SCENE_EINVAL;
}

static bool terminate_sector(struct scene_fat32 *fs, uint32_t lba) {
    uint8_t bytes[SECTOR];
    if (!fat_read(fs, lba, bytes)) {
        return false;
    }
    bytes[0] = 0;
    return fat_write(fs, lba, bytes);
}

static int publish_entry(struct scene_fat32 *fs, struct vacancy *empty,
        const uint8_t entry[32]) {
    if (empty->extend) {
        uint32_t extra;
        const int error = allocate(fs, &extra);
        if (error != 0 || !set_link(fs, empty->tail, extra)) {
            return error != 0 ? error : -SCENE_EIO;
        }
        empty->slot.sector = sector(fs, extra);
    }
    /* Keep the end marker ahead of stale records in a formerly longer directory. */
    uint8_t bytes[SECTOR];
    if ((empty->next_sector != 0 && !terminate_sector(fs, empty->next_sector)) ||
        empty->slot.sector == 0 || !fat_read(fs, empty->slot.sector, bytes)) {
        return -SCENE_EIO;
    }
    if (empty->end && empty->slot.offset + 32U < SECTOR) {
        bytes[empty->slot.offset + 32U] = 0;
    }
    memcpy(bytes + empty->slot.offset, entry, 32);
    return fat_write(fs, empty->slot.sector, bytes) ? 0 : -SCENE_EIO;
}

static int create_entry(struct scene_fat32 *fs, uint32_t parent, const uint8_t key[11],
        struct vacancy *empty, bool folder, struct scene_fat_file *file) {
    int error = fat_begin(fs);
    if (error != 0) {
        return error;
    }
    uint32_t child = 0;
    if (folder) {
        error = allocate(fs, &child);
        if (error == 0) {
            uint8_t bytes[SECTOR] = {0};
            initialize_entry(bytes, dot, true, child);
            initialize_entry(bytes + 32, dotdot, true, parent == fs->root ? 0 : parent);
            if (!fat_write(fs, sector(fs, child), bytes)) {
                error = -SCENE_EIO;
            }
        }
    }
    if (error == 0) {
        uint8_t entry[32];
        initialize_entry(entry, key, folder, child);
        error = publish_entry(fs, empty, entry);
    }
    error = fat_end(fs, error);
    if (error == 0) {
        *file = empty->slot;
    }
    return error;
}

int scene_fat_mkdir(struct scene_fat32 *fs, uint32_t parent, const char *name) {
    uint8_t key[11];
    if (!short_name(name, key)) {
        return -SCENE_EINVAL;
    }
    struct scene_fat_info info;
    struct vacancy empty = {0};
    const int error = scan(fs, parent, key, &info, &empty, 0, 0);
    if (error != -SCENE_ENOENT) {
        return error != 0 ? error : -SCENE_EEXIST;
    }
    return create_entry(fs, parent, key, &empty, true, &info.file);
}

/* Validate the complete chain before permitting writes or releasing clusters.
 * A cycle cannot have the required terminal link at the declared size. */
static uint32_t cluster_count(uint32_t bytes) {
    return bytes == 0 ? 0 : (bytes - 1U) / SECTOR + 1U;
}

static bool chain(struct scene_fat32 *fs, uint32_t cluster, uint32_t count) {
    if (count == 0) {
        return cluster == 0;
    }
    if (count > fs->limit - 2U) {
        return false;
    }
    while (count-- != 0) {
        uint32_t next;
        if (cluster == fs->root || !link_value(fs, cluster, &next)) {
            return false;
        }
        if (count == 0) {
            return next >= EOC;
        }
        cluster = next;
    }
    return false;
}

/* No live entry may refer to the detached chain. Each batch commits both
 * FAT copies alongside the new cursor. On rollback the old cursor survives. */
static int release_batch(struct scene_fat32 *fs) {
    while (fs->remaining != 0 && fat_room(fs, 2)) {
        uint32_t next;
        if (fs->pending == fs->root || !link_value(fs, fs->pending, &next) ||
            (fs->remaining == 1U ? next < EOC : !valid(fs, next)) ||
            !set_link(fs, fs->pending, 0)) {
            return -SCENE_EIO;
        }
        --fs->remaining;
        fs->pending = fs->remaining == 0 ? 0 : next;
    }
    return 0;
}

static int resume_release(struct scene_fat32 *fs) {
    if (!chain(fs, fs->pending, fs->remaining)) {
        return -SCENE_EIO;
    }
    while (fs->remaining != 0) {
        int error = fat_begin(fs);
        if (error == 0) {
            error = fat_end(fs, release_batch(fs));
        }
        if (error != 0) {
            return error;
        }
    }
    return 0;
}

static int detach(struct scene_fat32 *fs, struct scene_fat_file file,
        const uint8_t bytes[SECTOR], uint32_t cluster, uint32_t size) {
    int error = fat_begin(fs);
    if (error != 0) {
        return error;
    }
    fs->pending = cluster;
    fs->remaining = cluster_count(size);
    error = fat_end(fs, fat_write(fs, file.sector, bytes) ? release_batch(fs) : -SCENE_EIO);
    if (error == 0 && fs->remaining != 0) {
        error = resume_release(fs);
        if (error != 0) {
            fs->failed = true;
        }
    }
    return error;
}

/* Validate the complete directory and count its sectors before retiring the
 * parent entry. Deleted slots are harmless, other live records prevent rmdir. */
static int empty_size(struct scene_fat32 *fs, uint32_t parent, uint32_t child, uint32_t *size) {
    uint32_t cluster = child;
    for (uint32_t i = 0; i < DIRECTORY_LIMIT; ++i) {
        uint32_t next;
        uint8_t block[SECTOR];
        if (cluster == parent || cluster == fs->root || !link_value(fs, cluster, &next) ||
            !fat_read(fs, sector(fs, cluster), block) ||
            (i == 0 && !dots_match(fs, block, child, parent))) {
            return -SCENE_EIO;
        }
        for (size_t off = i == 0 ? 64U : 0U; off < SECTOR; off += 32U) {
            if (block[off] != 0 && block[off] != 0xe5U) {
                return -SCENE_ENOTEMPTY;
            }
        }
        if (next >= EOC) {
            *size = (i + 1U) * SECTOR;
            return 0;
        }
        if (!valid(fs, next) || next == cluster || next == child) {
            return -SCENE_EIO;
        }
        cluster = next;
    }
    return -SCENE_EIO;
}

int scene_fat_remove(struct scene_fat32 *fs, uint32_t parent, const struct scene_fat_info *info) {
    if (info->read_only || info->long_name) {
        return -SCENE_EROFS;
    }
    uint32_t length = info->size;
    if (info->directory) {
        const int error = empty_size(fs, parent, info->cluster, &length);
        if (error != 0) {
            return error;
        }
    } else if (!chain(fs, info->cluster, cluster_count(length))) {
        return -SCENE_EIO;
    }
    const struct scene_fat_file file = info->file;
    uint8_t bytes[SECTOR];
    if (!fat_read(fs, file.sector, bytes)) {
        return -SCENE_EIO;
    }
    uint8_t *entry = bytes + file.offset;
    if (entry[0] == 0 || entry[0] == 0xe5U || first(entry) != info->cluster ||
        get32(entry + 28) != info->size) {
        return -SCENE_EIO;
    }
    entry[0] = 0xe5U;
    return detach(fs, file, bytes, info->cluster, length);
}

int scene_fat_rename(struct scene_fat32 *fs, uint32_t parent, const struct scene_fat_info *info,
        uint32_t destination, const char *name) {
    if (info->read_only || info->long_name) {
        return -SCENE_EROFS;
    }
    uint8_t key[11];
    if (!short_name(name, key) || (info->directory && info->cluster == destination)) {
        return -SCENE_EINVAL;
    }
    struct scene_fat_info existing;
    struct vacancy empty = {0};
    int error = scan(fs, destination, key, &existing, parent == destination ? 0 : &empty, 0, 0);
    if (error != -SCENE_ENOENT) {
        return error != 0 ? error : -SCENE_EEXIST;
    }
    const struct scene_fat_file file = info->file;
    uint8_t bytes[SECTOR];
    if (!fat_read(fs, file.sector, bytes)) {
        return -SCENE_EIO;
    }
    uint8_t *entry = bytes + file.offset;
    if (entry[0] == 0 || entry[0] == 0xe5U || first(entry) != info->cluster ||
        get32(entry + 28) != info->size || (!info->directory &&
            !chain(fs, info->cluster, cluster_count(info->size)))) {
        return -SCENE_EIO;
    }
    error = fat_begin(fs);
    if (error != 0) {
        return error;
    }
    memcpy(entry, key, 11);
    entry[12] = 0;
    if (parent != destination) {
        error = publish_entry(fs, &empty, entry);
        if (error == 0 && info->directory) {
            uint8_t dots[SECTOR];
            const uint32_t lba = sector(fs, info->cluster);
            if (!fat_read(fs, lba, dots) || !dots_match(fs, dots, info->cluster, parent)) {
                error = -SCENE_EIO;
            } else {
                set_first(dots + 32, destination == fs->root ? 0 : destination);
                if (!fat_write(fs, lba, dots)) {
                    error = -SCENE_EIO;
                }
            }
        }
        entry[0] = 0xe5U;
    }
    if (error == 0 && !fat_write(fs, file.sector, bytes)) {
        error = -SCENE_EIO;
    }
    return fat_end(fs, error);
}

int scene_fat_open(struct scene_fat32 *fs, uint32_t parent, const char *name,
    bool writable, bool create, bool truncate, struct scene_fat_file *file) {
    uint8_t key[11];
    if ((!writable && (create || truncate)) || !short_name(name, key)) {
        return -SCENE_EINVAL;
    }
    struct scene_fat_info info;
    struct vacancy empty = {0};
    const int error = scan(fs, parent, key, &info, create ? &empty : 0, 0, 0);
    if (error == -SCENE_ENOENT && create) {
        return create_entry(fs, parent, key, &empty, false, file);
    }
    if (error != 0 || info.directory) {
        return error != 0 ? error : -SCENE_EISDIR;
    }
    *file = info.file;
    uint8_t bytes[SECTOR];
    if (!fat_read(fs, file->sector, bytes)) {
        return -SCENE_EIO;
    }
    uint8_t *entry = bytes + file->offset;
    if (writable && (entry[11] & 1U) != 0) {
        return -SCENE_EROFS;
    }
    const uint32_t cluster = first(entry);
    const uint32_t size = get32(entry + 28);
    if (!chain(fs, cluster, cluster_count(size))) {
        return -SCENE_EIO;
    }
    if (truncate) {
        set_first(entry, 0);
        put32(entry + 28, 0);
        return detach(fs, *file, bytes, cluster, size);
    }
    return 0;
}

int64_t scene_fat_size(struct scene_fat32 *fs, const struct scene_fat_file *file) {
    uint8_t bytes[SECTOR];
    if (!fat_read(fs, file->sector, bytes)) {
        return -SCENE_EIO;
    }
    return get32(bytes + file->offset + 28);
}

static int64_t transfer(struct scene_fat32 *fs, const struct scene_fat_file *file,
    uint64_t pos, uint8_t *out, const uint8_t *in, size_t size) {
    uint8_t directory_bytes[SECTOR];
    if (!fat_read(fs, file->sector, directory_bytes)) {
        return -SCENE_EIO;
    }
    uint8_t *entry = directory_bytes + file->offset;
    const uint32_t length = get32(entry + 28);
    if (out != 0 && pos >= length) {
        return 0;
    }
    if (pos > length || (in != 0 && size > UINT32_MAX - pos)) {
        return -SCENE_EFBIG;
    }
    if (out != 0 && size > length - pos) {
        size = length - pos;
    }
    uint32_t cluster = first(entry);
    uint32_t previous = 0;
    for (uint64_t skip = pos / SECTOR; skip != 0; --skip) {
        previous = cluster;
        if (!link_value(fs, cluster, &cluster)) {
            return -SCENE_EIO;
        }
    }
    size_t done = 0;
    while (done < size) {
        /* Worst case for one more sector is one data block, two FAT
         * mirror pairs and the directory entry. Return a short write. */
        if (in && !fat_room(fs, 6)) {
            break;
        }
        uint8_t bytes[SECTOR];
        const size_t offset = pos % SECTOR;
        const size_t n = size - done < SECTOR - offset ? size - done : SECTOR - offset;
        if (in != 0 && pos >= length && offset == 0 && (cluster == 0 || cluster >= EOC)) {
            const int error = allocate(fs, &cluster);
            if (error != 0) {
                return done != 0 && error == -SCENE_ENOSPC ? (int64_t)done : error;
            }
            if (previous == 0) {
                set_first(entry, cluster);
            } else if (!set_link(fs, previous, cluster)) {
                return -SCENE_EIO;
            }
        }
        if (!valid(fs, cluster) || cluster == fs->root ||
            !fat_read(fs, sector(fs, cluster), bytes)) {
            return -SCENE_EIO;
        }
        for (size_t i = 0; i < n; ++i) {
            if (in == 0) {
                out[done + i] = bytes[offset + i];
            } else {
                bytes[offset + i] = in[done + i];
            }
        }
        pos += n;
        done += n;
        if (in != 0) {
            if (!fat_write(fs, sector(fs, cluster), bytes)) {
                return -SCENE_EIO;
            }
            if (pos > length) {
                put32(entry + 28, (uint32_t)pos);
                if (!fat_write(fs, file->sector, directory_bytes)) {
                    return -SCENE_EIO;
                }
            }
        }
        previous = cluster;
        if (done < size && !link_value(fs, cluster, &cluster)) {
            return -SCENE_EIO;
        }
    }
    return (int64_t)done;
}

int64_t scene_fat_read(struct scene_fat32 *fs, const struct scene_fat_file *file,
    uint64_t pos, void *buffer, size_t size) {
    return transfer(fs, file, pos, buffer, 0, size);
}

int64_t scene_fat_write(struct scene_fat32 *fs, const struct scene_fat_file *file,
    uint64_t pos, const void *buffer, size_t size) {
    int error = fat_begin(fs);
    if (error != 0) {
        return error;
    }
    const int64_t count = transfer(fs, file, pos, 0, buffer, size);
    error = fat_end(fs, count < 0 ? (int)count : 0);
    return error != 0 ? error : count;
}
