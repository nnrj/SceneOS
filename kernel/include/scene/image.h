#ifndef SCENE_IMAGE_H
#define SCENE_IMAGE_H

#include <scene/address_space.h>

#define SCENE_PATH_MAX 128U
#define SCENE_INITRAMFS_FILES 128U

struct scene_file_image {
    const uint8_t *bytes;
    size_t size;
};

struct scene_initramfs {
    size_t count;
    struct {
        const char *name;
        bool executable;
        struct scene_file_image image;
    } files[SCENE_INITRAMFS_FILES];
};

/* Mount immutable storage. Archive bytes must outlive the index. */
bool scene_initramfs_mount(struct scene_initramfs *fs, const uint8_t *bytes, size_t size);
const struct scene_file_image *scene_initramfs_open(
    const struct scene_initramfs *fs, const char *path, bool executable
);
struct scene_image_start;
bool scene_elf_interpreted(const struct scene_file_image *file);
bool scene_elf_load(scene_space_id space, const void *image, struct scene_image_start *start);

#endif
