#ifndef SCENE_LIBC_SCENE_H
#define SCENE_LIBC_SCENE_H

#include <scene/abi.h>
#include <stddef.h>
#include <stdint.h>

int64_t scene_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d);
_Noreturn void _Exit(int code);
int scene_abi_query(struct scene_abi_info *info);
int64_t getpid(void);
int64_t getppid(void);
int scene_cpu_index(void);
int scene_cpu_available(void);
int scene_cpu_affinity(void);
int scene_set_affinity(uint32_t mask);
int sleep_until(uint64_t deadline_ns);
void *scene_map(size_t bytes);
int scene_unmap(void *base);
int64_t spawn(size_t argc, const char *const *argv);
int64_t spawn_io(size_t argc, const char *const *argv, int input, int output);
int pipe(int ends[2]);
int pollfd(int fd);
int write_all(int fd, const void *data, size_t size);
int64_t waitpid(uint64_t pid, struct scene_exit_status *status);
int64_t write(int fd, const void *data, size_t size);
int64_t read(int fd, void *data, size_t size);
int open(const char *path, unsigned flags);
int close(int fd);
int dup2(int source, int target);
int64_t lseek(int fd, int64_t offset, unsigned origin);
int listdir(const char *path, size_t index, char name[SCENE_NAME_MAX]);
int listdir_ex(const char *path, size_t index, char *name, size_t capacity);
int chdir(const char *path);
int getcwd(char *path, size_t size);
int mkdir(const char *path);
int unlink(const char *path);
int rmdir(const char *path);
int stat(const char *path, struct scene_stat *info);
int rename(const char *source, const char *target);
int publish(int fd, const char *target);
int64_t fs_revision(void);
int64_t dir_revision(const char *path);
int dir_index(const char *path, int64_t revision);
int pci_info(size_t index, struct scene_pci_info *info);
int audio_open(void);
int audio_write(const int16_t *stereo, size_t frames);
int audio_volume(unsigned percent);
int audio_drain(void);
int audio_close(void);
int fs_guarded(int64_t revision, uint64_t operation, const char *path, uintptr_t argument);
int puts(const char *text);
int64_t send_message(uint64_t pid, const void *bytes, size_t size, uint64_t deadline);
int64_t receive_message(struct scene_message *message, uint64_t deadline);
int request_call(uint64_t pid, struct scene_request *request, uint64_t deadline);
int request_next(struct scene_request *request, uint64_t deadline);
int request_reply(uint64_t token, const void *bytes, size_t size);
int64_t request_peer(uint64_t token);
int64_t request_parent(uint64_t token);
int64_t service_pid(unsigned service);
int scene_random(void *data, size_t size);

#endif
