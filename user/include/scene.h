#ifndef SCENE_LIBC_SCENE_H
#define SCENE_LIBC_SCENE_H

#include <scene/abi.h>
#include <stddef.h>
#include <stdint.h>

int64_t scene_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d);
_Noreturn void _Exit(int code);
int64_t getpid(void);
int64_t getppid(void);
int64_t spawn(size_t argc, const char *const *argv);
int64_t waitpid(uint64_t pid, struct scene_exit_status *status);
int64_t write(int fd, const void *data, size_t size);
int puts(const char *text);
int64_t send_message(uint64_t pid, const void *bytes, size_t size, uint64_t deadline);
int64_t receive_message(struct scene_message *message, uint64_t deadline);

#endif
