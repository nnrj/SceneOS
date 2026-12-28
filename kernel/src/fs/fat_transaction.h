#ifndef SCENE_FAT_TRANSACTION_H
#define SCENE_FAT_TRANSACTION_H

#include <scene/fat32.h>

/* Private to FAT32. Only the serialized VFS or mount recovery owns a batch. */
bool fat_recover(struct scene_fat32 *fs, const uint8_t *boot);
int fat_begin(struct scene_fat32 *fs);
int fat_end(struct scene_fat32 *fs, int error);
bool fat_room(const struct scene_fat32 *fs, size_t count);
bool fat_read(struct scene_fat32 *fs, uint32_t lba, uint8_t *bytes);
bool fat_write(struct scene_fat32 *fs, uint32_t lba, const uint8_t *bytes);

#endif
