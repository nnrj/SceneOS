#ifndef SCENE_FAT32_H
#define SCENE_FAT32_H

#include <scene/block.h>

struct fat_transaction;

struct scene_fat32 {
    const struct scene_block_device *disk;
    uint64_t revision; /* Mount-local, changes after each nonempty transaction. */
    uint32_t fat;
    uint32_t fat_size;
    uint32_t data;
    uint32_t limit;
    uint32_t root;
    uint32_t next_free;
    struct fat_transaction *transaction;
    uint32_t pending;
    uint32_t remaining;
    bool journal;
    bool legacy;
    bool failed;
};

/* Last transferred cluster, private to this open file description.
 * A zero cluster is invalid. Never persist a hint across mounts. */
struct scene_fat_cursor {
    uint64_t revision;
    uint32_t index;
    uint32_t cluster;
};

struct scene_fat_file {
    uint32_t sector;
    uint32_t offset;
    uint32_t start;
    uint16_t begin;
    uint8_t parts;
    struct scene_fat_cursor cursor;
};

struct scene_fat_info {
    struct scene_fat_file file;
    uint32_t index; /* Logical index in the parent, valid on path lookup. */
    uint32_t cluster;
    uint32_t size;
    bool directory;
    bool read_only;
};

/* The VFS serializes operations and pins directory entries of live files.
 * A directory is identified by its first cluster, a name by one component. */
bool scene_fat_mount(struct scene_fat32 *fs, const struct scene_block_device *disk);
int scene_fat_lookup(struct scene_fat32 *fs, uint32_t parent, const char *name,
    struct scene_fat_info *info);
int scene_fat_mkdir(struct scene_fat32 *fs, uint32_t parent, const char *name);
int scene_fat_remove(struct scene_fat32 *fs, uint32_t parent, const struct scene_fat_info *info);
int scene_fat_rename(struct scene_fat32 *fs, uint32_t parent, const struct scene_fat_info *info,
    uint32_t destination, const char *name);
int scene_fat_fstat(struct scene_fat32 *fs, uint32_t parent, struct scene_fat_file file,
    struct scene_fat_info *info);
int scene_fat_open(struct scene_fat32 *fs, uint32_t parent, const char *name,
    bool writable, bool create, bool truncate, struct scene_fat_file *file);
int64_t scene_fat_size(struct scene_fat32 *fs, const struct scene_fat_file *file);
int64_t scene_fat_read(struct scene_fat32 *fs, struct scene_fat_file *file,
    uint64_t pos, void *buffer, size_t size);
int64_t scene_fat_write(struct scene_fat32 *fs, struct scene_fat_file *file,
    uint64_t pos, const void *buffer, size_t size);
int scene_fat_list(struct scene_fat32 *fs, uint32_t directory, size_t index, char *name,
    size_t capacity, bool legacy);

#endif
