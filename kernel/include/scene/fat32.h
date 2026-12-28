#ifndef SCENE_FAT32_H
#define SCENE_FAT32_H

#include <scene/block.h>

struct scene_fat32 {
    const struct scene_block_device *disk;
    uint32_t fat;
    uint32_t fat_size;
    uint32_t data;
    uint32_t limit;
    uint32_t root;
    uint32_t next_free;
};

struct scene_fat_file {
    uint32_t sector;
    uint32_t offset;
};

/* Callers serialize whole file operations on the BSP. Locations refer to
 * persistent short entries and survive close. No deletion or renaming yet. */
bool scene_fat_mount(struct scene_fat32 *fs, const struct scene_block_device *disk);
int scene_fat_open(struct scene_fat32 *fs, const char *name,
    bool writable, bool create, bool truncate, struct scene_fat_file *file);
int64_t scene_fat_size(struct scene_fat32 *fs, const struct scene_fat_file *file);
int64_t scene_fat_read(struct scene_fat32 *fs, const struct scene_fat_file *file,
    uint64_t pos, void *buffer, size_t size);
int64_t scene_fat_write(struct scene_fat32 *fs, const struct scene_fat_file *file,
    uint64_t pos, const void *buffer, size_t size);
int scene_fat_list(struct scene_fat32 *fs, size_t index, char name[13]);

#endif
