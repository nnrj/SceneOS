#ifndef SCENE_VFS_H
#define SCENE_VFS_H

#include <scene/abi.h>
#include <scene/boot.h>
#include <scene/image.h>

struct scene_open_file;
#define SCENE_PATH_DEPTH 128U
struct scene_files {
    struct scene_files *next;
    uint32_t cwd_clusters[SCENE_PATH_DEPTH + 1U];
    struct scene_open_file *entries[SCENE_FD_MAX];
    char cwd[SCENE_PATH_CAP];
};

void scene_vfs_init(const struct scene_initramfs *root, enum scene_disk_kind kind);
bool scene_vfs_start(void);
void scene_vfs_abort_start(void);
/* Only the trusted init may switch its input to a new serial session. */
bool scene_vfs_recover_console(void);
const struct scene_file_image *scene_vfs_executable(const char *path);
void scene_files_init(struct scene_files *files, const struct scene_files *parent);
bool scene_files_redirect(struct scene_files *files, uint64_t input, uint64_t output);
bool scene_files_valid_streams(const struct scene_files *files, uint64_t input, uint64_t output);
void scene_files_release(struct scene_files *files);
struct scene_files *scene_process_files(void);
bool scene_vfs_local(uint64_t number, uint64_t fd);
#if defined(SCENEOS_FILES_SELF_TEST)
void scene_test_disk_coverage(void);
#endif
#if defined(SCENEOS_SHELL_SELF_TEST)
void scene_test_stream_coverage(void);
#endif
int64_t scene_vfs_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d);

#endif
