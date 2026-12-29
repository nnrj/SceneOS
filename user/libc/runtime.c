#include <scene.h>
#include <errno.h>
#include <string.h>

extern int64_t scene_raw_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d);
#if defined(SCENE_INTERPRETER_RUNTIME)
/* Leave the entire static TLS template to the application. The linker
 * runs before any application code in the single startup thread. */
static int last_error;
#else
static _Thread_local int last_error;
#endif

int *scene_errno_location(void) {
    return &last_error;
}

int64_t dir_revision(const char *path) {
    return scene_call(SCENE_SYS_DIR_REVISION, (uintptr_t)path, 0, 0, 0);
}

int scene_abi_query(struct scene_abi_info *info) {
    return (int)scene_call(SCENE_SYS_ABI, (uintptr_t)info, info ? sizeof(*info) : 0, 0, 0);
}

int audio_open(void) {
    return (int)scene_call(SCENE_SYS_AUDIO, SCENE_AUDIO_OPEN, 0, 0, 0);
}

int audio_write(const int16_t *stereo, size_t frames) {
    return (int)scene_call(SCENE_SYS_AUDIO, SCENE_AUDIO_WRITE, (uintptr_t)stereo, frames, 0);
}

int audio_volume(unsigned percent) {
    return (int)scene_call(SCENE_SYS_AUDIO, SCENE_AUDIO_VOLUME, percent, 0, 0);
}

int audio_drain(void) {
    return (int)scene_call(SCENE_SYS_AUDIO, SCENE_AUDIO_DRAIN, 0, 0, 0);
}

int audio_close(void) {
    return (int)scene_call(SCENE_SYS_AUDIO, SCENE_AUDIO_CLOSE, 0, 0, 0);
}

int pci_info(size_t index, struct scene_pci_info *info) {
    return (int)scene_call(SCENE_SYS_PCI_INFO, index, (uintptr_t)info, sizeof(*info), 0);
}

int64_t scene_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    const int64_t result = scene_raw_call(number, a, b, c, d);
    if (result < 0 && result >= -4095) {
        last_error = (int)-result;
    }
    return result;
}

_Noreturn void _Exit(int code) {
    (void)scene_call(SCENE_SYS_EXIT, (uint32_t)code, 0, 0, 0);
    __builtin_trap();
}

int64_t getpid(void) {
    return scene_call(SCENE_SYS_GETPID, 0, 0, 0, 0);
}

int64_t getppid(void) {
    return scene_call(SCENE_SYS_GETPPID, 0, 0, 0, 0);
}

int scene_cpu_index(void) {
    return (int)scene_call(SCENE_SYS_CPU, SCENE_CPU_CURRENT, 0, 0, 0);
}

int scene_cpu_available(void) {
    return (int)scene_call(SCENE_SYS_CPU, SCENE_CPU_AVAILABLE, 0, 0, 0);
}

int scene_cpu_affinity(void) {
    return (int)scene_call(SCENE_SYS_CPU, SCENE_CPU_AFFINITY, 0, 0, 0);
}

int scene_set_affinity(uint32_t mask) {
    return (int)scene_call(SCENE_SYS_AFFINITY, mask, 0, 0, 0);
}

int sleep_until(uint64_t deadline_ns) {
    return (int)scene_call(SCENE_SYS_SLEEP_UNTIL, deadline_ns, 0, 0, 0);
}

void *scene_map(size_t bytes) {
    const int64_t result = scene_call(SCENE_SYS_MAP_ANON, bytes, 0, 0, 0);
    return result < 0 ? 0 : (void *)(uintptr_t)result;
}

int scene_unmap(void *base) {
    return (int)scene_call(SCENE_SYS_UNMAP, (uintptr_t)base, 0, 0, 0);
}

int64_t spawn(size_t argc, const char *const *argv) {
    return scene_call(SCENE_SYS_SPAWN, argc, (uintptr_t)argv, 0, 0);
}

int64_t spawn_io(size_t argc, const char *const *argv, int input, int output) {
    return scene_call(SCENE_SYS_SPAWN_IO, argc, (uintptr_t)argv, (uint32_t)input, (uint32_t)output);
}

int pipe(int ends[2]) {
    return (int)scene_call(SCENE_SYS_PIPE, (uintptr_t)ends, 0, 0, 0);
}

int pollfd(int fd) {
    return (int)scene_call(SCENE_SYS_POLL, (uint32_t)fd, 0, 0, 0);
}

int64_t waitpid(uint64_t pid, struct scene_exit_status *status) {
    return scene_call(SCENE_SYS_WAIT, pid, (uintptr_t)status, 0, 0);
}

int64_t write(int fd, const void *data, size_t size) {
    return scene_call(SCENE_SYS_WRITE, (uint32_t)fd, (uintptr_t)data, size, 0);
}

int64_t read(int fd, void *data, size_t size) {
    return scene_call(SCENE_SYS_READ, (uint32_t)fd, (uintptr_t)data, size, 0);
}

int open(const char *path, unsigned flags) {
    return (int)scene_call(SCENE_SYS_OPEN, (uintptr_t)path, flags, 0, 0);
}

int close(int fd) {
    return (int)scene_call(SCENE_SYS_CLOSE, (uint32_t)fd, 0, 0, 0);
}

int dup2(int source, int target) {
    return (int)scene_call(SCENE_SYS_DUP2, (uint32_t)source, (uint32_t)target, 0, 0);
}

int64_t lseek(int fd, int64_t offset, unsigned origin) {
    return scene_call(SCENE_SYS_SEEK, (uint32_t)fd, (uint64_t)offset, origin, 0);
}

int listdir(const char *path, size_t index, char name[SCENE_NAME_MAX]) {
    return (int)scene_call(SCENE_SYS_LIST, (uintptr_t)path, index, (uintptr_t)name, 0);
}

int listdir_ex(const char *path, size_t index, char *name, size_t capacity) {
    return (int)scene_call(SCENE_SYS_LIST_EX, (uintptr_t)path, index, (uintptr_t)name, capacity);
}

int chdir(const char *path) {
    return (int)scene_call(SCENE_SYS_CHDIR, (uintptr_t)path, 0, 0, 0);
}

int getcwd(char *path, size_t size) {
    return (int)scene_call(SCENE_SYS_GETCWD, (uintptr_t)path, size, 0, 0);
}

int mkdir(const char *path) {
    return (int)scene_call(SCENE_SYS_MKDIR, (uintptr_t)path, 0, 0, 0);
}

int unlink(const char *path) {
    return (int)scene_call(SCENE_SYS_UNLINK, (uintptr_t)path, 0, 0, 0);
}

int rmdir(const char *path) {
    return (int)scene_call(SCENE_SYS_RMDIR, (uintptr_t)path, 0, 0, 0);
}

int stat(const char *path, struct scene_stat *info) {
    return (int)scene_call(SCENE_SYS_STAT, (uintptr_t)path, (uintptr_t)info, 0, 0);
}

int rename(const char *source, const char *target) {
    return (int)scene_call(SCENE_SYS_RENAME, (uintptr_t)source, (uintptr_t)target, 0, 0);
}

int publish(int fd, const char *target) {
    return (int)scene_call(SCENE_SYS_PUBLISH, (uint32_t)fd, (uintptr_t)target, 0, 0);
}

int64_t fs_revision(void) {
    return scene_call(SCENE_SYS_FS_REVISION, 0, 0, 0, 0);
}

int dir_index(const char *path, int64_t revision) {
    return (int)scene_call(SCENE_SYS_DIR_INDEX, (uintptr_t)path, (uint64_t)revision, 0, 0);
}

int fs_guarded(int64_t revision, uint64_t operation, const char *path, uintptr_t argument) {
    return (int)scene_call(SCENE_SYS_FS_GUARDED, (uint64_t)revision,
        operation, (uintptr_t)path, argument);
}

int write_all(int fd, const void *data, size_t left) {
    const char *text = data;
    while (left != 0) {
        const int64_t count = write(fd, text, left);
        if (count <= 0) {
            return -1;
        }
        text += count;
        left -= (size_t)count;
    }
    return 0;
}

int puts(const char *text) {
    return write_all(1, text, strlen(text)) == 0 ? write_all(1, "\n", 1) : -1;
}

int64_t send_message(uint64_t pid, const void *bytes, size_t size, uint64_t deadline) {
    return scene_call(SCENE_SYS_SEND, pid, (uintptr_t)bytes, size, deadline);
}

int64_t receive_message(struct scene_message *message, uint64_t deadline) {
    return scene_call(SCENE_SYS_RECEIVE, (uintptr_t)message, deadline, 0, 0);
}

int request_call(uint64_t pid, struct scene_request *request, uint64_t deadline) {
    return (int)scene_call(SCENE_SYS_REQUEST, SCENE_REQUEST_CALL, pid, (uintptr_t)request, deadline);
}

int request_next(struct scene_request *request, uint64_t deadline) {
    return (int)scene_call(SCENE_SYS_REQUEST, SCENE_REQUEST_NEXT, 0, (uintptr_t)request, deadline);
}

int request_reply(uint64_t token, const void *bytes, size_t size) {
    return (int)scene_call(SCENE_SYS_REQUEST, SCENE_REQUEST_REPLY, token, (uintptr_t)bytes, size);
}

int scene_random(void *data, size_t size) {
    return (int)scene_call(SCENE_SYS_RANDOM, (uintptr_t)data, size, 0, 0);
}

int64_t service_pid(unsigned service) {
    return scene_call(SCENE_SYS_SERVICE, service, 0, 0, 0);
}

int64_t request_peer(uint64_t token) {
    return scene_call(SCENE_SYS_REQUEST, SCENE_REQUEST_PEER, token, 0, 0);
}

int64_t request_parent(uint64_t token) {
    return scene_call(SCENE_SYS_REQUEST, SCENE_REQUEST_PARENT, token, 0, 0);
}
