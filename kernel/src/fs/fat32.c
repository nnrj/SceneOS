#include <scene/abi.h>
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

static bool read_sector(struct scene_fat32 *fs, uint32_t lba, uint8_t *bytes) {
    return scene_block_read(fs->disk, lba, 1, bytes) == SCENE_BLOCK_OK;
}

static bool write_sector(struct scene_fat32 *fs, uint32_t lba, const uint8_t *bytes) {
    return scene_block_write(fs->disk, lba, 1, bytes) == SCENE_BLOCK_OK;
}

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
    if (!valid(fs, cluster) || !read_sector(fs, lba, bytes)) {
        return false;
    }
    *value = get32(bytes + offset) & MASK;
    return read_sector(fs, lba + fs->fat_size, bytes) &&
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
        if (!read_sector(fs, copy, bytes)) {
            return false;
        }
        put32(bytes + offset, (get32(bytes + offset) & ~MASK) | value);
        if (!write_sector(fs, copy, bytes)) {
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
    if (!link_value(&volume, root, &link) || (link < EOC && !valid(&volume, link))) {
        return false;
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
            if (!write_sector(fs, sector(fs, cluster), zero) || !set_link(fs, cluster, MASK)) {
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
                link == fs->root)) || !read_sector(fs, sector(fs, cluster), block) ||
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
                next == fs->root)) || !read_sector(fs, lba, bytes)) {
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
    if (!read_sector(fs, lba, bytes)) {
        return false;
    }
    bytes[0] = 0;
    return write_sector(fs, lba, bytes);
}

static int create_entry(struct scene_fat32 *fs, uint32_t parent, const uint8_t key[11],
        struct vacancy *empty, bool folder, struct scene_fat_file *file) {
    uint8_t bytes[SECTOR];
    uint32_t child = 0;
    if (folder) {
        const int error = allocate(fs, &child);
        if (error != 0) {
            return error;
        }
        memset(bytes, 0, sizeof(bytes));
        initialize_entry(bytes, dot, true, child);
        initialize_entry(bytes + 32, dotdot, true, parent == fs->root ? 0 : parent);
        if (!write_sector(fs, sector(fs, child), bytes)) {
            (void)set_link(fs, child, 0);
            return -SCENE_EIO;
        }
    }
    if (empty->extend) {
        uint32_t extra;
        const int error = allocate(fs, &extra);
        if (error != 0 || !set_link(fs, empty->tail, extra)) {
            if (child != 0 && !set_link(fs, child, 0)) {
                return -SCENE_EIO;
            }
            return error != 0 ? error : -SCENE_EIO;
        }
        empty->slot.sector = sector(fs, extra);
    }
    /* Move the end marker before publishing so stale slots beyond a
     * previously terminated directory cannot reappear. */
    if ((empty->next_sector != 0 && !terminate_sector(fs, empty->next_sector)) ||
        empty->slot.sector == 0 || !read_sector(fs, empty->slot.sector, bytes)) {
        if (child != 0) {
            (void)set_link(fs, child, 0);
        }
        return -SCENE_EIO;
    }
    if (empty->end && empty->slot.offset + 32U < SECTOR) {
        bytes[empty->slot.offset + 32U] = 0;
    }
    initialize_entry(bytes + empty->slot.offset, key, folder, child);
    /* A failed publication may still have reached the device. Never recycle
     * a possibly referenced cluster. */
    if (!write_sector(fs, empty->slot.sector, bytes)) {
        return -SCENE_EIO;
    }
    *file = empty->slot;
    return 0;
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
static bool chain(struct scene_fat32 *fs, uint32_t cluster, uint32_t size, bool release) {
    if (size == 0) {
        return cluster == 0;
    }
    uint32_t count = (size - 1U) / SECTOR + 1U;
    if (count > fs->limit - 2U) {
        return false;
    }
    while (count-- != 0) {
        uint32_t next;
        if (cluster == fs->root || !link_value(fs, cluster, &next) ||
            (release && !set_link(fs, cluster, 0))) {
            return false;
        }
        if (count == 0) {
            return next >= EOC;
        }
        cluster = next;
    }
    return false;
}

/* Validate the complete directory and count its sectors before retiring the
 * parent entry. Deleted slots are harmless, other live records prevent rmdir. */
static int empty_size(struct scene_fat32 *fs, uint32_t parent, uint32_t child, uint32_t *size) {
    uint32_t cluster = child;
    for (uint32_t i = 0; i < DIRECTORY_LIMIT; ++i) {
        uint32_t next;
        uint8_t block[SECTOR];
        if (cluster == parent || cluster == fs->root || !link_value(fs, cluster, &next) ||
            !read_sector(fs, sector(fs, cluster), block) ||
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
    } else if (!chain(fs, info->cluster, length, false)) {
        return -SCENE_EIO;
    }
    const struct scene_fat_file file = info->file;
    uint8_t bytes[SECTOR];
    if (!read_sector(fs, file.sector, bytes)) {
        return -SCENE_EIO;
    }
    uint8_t *entry = bytes + file.offset;
    if (entry[0] == 0 || entry[0] == 0xe5U || first(entry) != info->cluster ||
        get32(entry + 28) != info->size) {
        return -SCENE_EIO;
    }
    entry[0] = 0xe5U;
    if (!write_sector(fs, file.sector, bytes) ||
        scene_block_flush(fs->disk) != SCENE_BLOCK_OK || !chain(fs, info->cluster, length, true)) {
        return -SCENE_EIO;
    }
    return 0;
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
    if (!read_sector(fs, file->sector, bytes)) {
        return -SCENE_EIO;
    }
    uint8_t *entry = bytes + file->offset;
    if (writable && (entry[11] & 1U) != 0) {
        return -SCENE_EROFS;
    }
    const uint32_t cluster = first(entry);
    const uint32_t size = get32(entry + 28);
    if (!chain(fs, cluster, size, false)) {
        return -SCENE_EIO;
    }
    if (truncate) {
        set_first(entry, 0);
        put32(entry + 28, 0);
        if (!write_sector(fs, file->sector, bytes) || scene_block_flush(fs->disk) != SCENE_BLOCK_OK ||
            !chain(fs, cluster, size, true)) {
            return -SCENE_EIO;
        }
    }
    return 0;
}

int64_t scene_fat_size(struct scene_fat32 *fs, const struct scene_fat_file *file) {
    uint8_t bytes[SECTOR];
    if (!read_sector(fs, file->sector, bytes)) {
        return -SCENE_EIO;
    }
    return get32(bytes + file->offset + 28);
}

static int64_t transfer(struct scene_fat32 *fs, const struct scene_fat_file *file,
    uint64_t pos, uint8_t *out, const uint8_t *in, size_t size) {
    uint8_t directory_bytes[SECTOR];
    if (!read_sector(fs, file->sector, directory_bytes)) {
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
        uint8_t bytes[SECTOR];
        const size_t offset = pos % SECTOR;
        const size_t n = size - done < SECTOR - offset ? size - done : SECTOR - offset;
        if (in != 0 && pos >= length && offset == 0 && (cluster == 0 || cluster >= EOC)) {
            const int error = allocate(fs, &cluster);
            if (error != 0) {
                return done != 0 ? (int64_t)done : error;
            }
            if (previous == 0) {
                set_first(entry, cluster);
            } else if (!set_link(fs, previous, cluster)) {
                /* Never recycle a possibly linked cluster after an I/O fault. */
                return -SCENE_EIO;
            }
        }
        if (!valid(fs, cluster) || cluster == fs->root ||
            !read_sector(fs, sector(fs, cluster), bytes)) {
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
            if (!write_sector(fs, sector(fs, cluster), bytes)) {
                return -SCENE_EIO;
            }
            if (pos > length) {
                put32(entry + 28, (uint32_t)pos);
                if (!write_sector(fs, file->sector, directory_bytes)) {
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
    return transfer(fs, file, pos, 0, buffer, size);
}
