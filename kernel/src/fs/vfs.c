#include <scene/ata.h>
#include <scene/fat32.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/serial.h>
#include <scene/slab.h>
#include <scene/thread.h>
#include <scene/vfs.h>

#define CHUNK 4096U

enum file_kind { CONSOLE, ARCHIVE, DISK, PIPE };
struct pipe;

struct scene_open_file {
    enum file_kind kind;
    uint32_t flags;
    size_t references;
    uint64_t position;
    union {
        const struct scene_file_image *image;
        struct scene_fat_file file;
        struct pipe *pipe;
    };
};

struct pipe {
    struct scene_open_file reader;
    struct scene_open_file writer;
    struct scene_wait_queue readable;
    struct scene_wait_queue writable;
    size_t head;
    size_t count;
    uint8_t bytes[CHUNK];
};

static struct scene_slab_cache file_cache = SCENE_SLAB_CACHE(struct scene_open_file);
static struct scene_open_file console_in = {.kind = CONSOLE, .flags = SCENE_O_RDONLY};
static struct scene_open_file console_out = {.kind = CONSOLE, .flags = SCENE_O_WRONLY};
static const struct scene_initramfs *archive;
static struct scene_block_device disk;
static struct scene_fat32 volume;
static bool mounted;

void scene_vfs_init(const struct scene_initramfs *root) {
    archive = root;
    mounted = scene_ata_probe("SCENEOS-DATA-0001", &disk) == SCENE_BLOCK_OK &&
        scene_fat_mount(&volume, &disk);
    scene_log_line(mounted ? "VFS: mounted FAT32 at /data" : "VFS: boot archive only");
}

static size_t copy_name(char *dst, const char *src) {
    size_t n = 0;
    while (src[n] != 0) {
        dst[n] = src[n];
        ++n;
    }
    dst[n] = 0;
    return n;
}

static bool same(const char *a, const char *b) {
    while (*a != 0 && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static bool prefix(const char *path, const char *part) {
    while (*part != 0) {
        if (*path++ != *part++) {
            return false;
        }
    }
    return true;
}

static bool directory(const char *path) {
    return same(path, "/") || same(path, "/bin") || same(path, "/share") ||
        (mounted && same(path, "/data"));
}

static int resolve(const struct scene_files *files, const char *path, char *out) {
    if (path[0] == 0) {
        return -SCENE_ENOENT;
    }
    size_t n = copy_name(out, path[0] == '/' || files == 0 ? "/" : files->cwd);
    while (*path != 0) {
        if (!directory(out)) {
            return -SCENE_ENOTDIR;
        }
        if (*path == '/') {
            ++path;
            continue;
        }
        const char *part = path;
        while (*path != 0 && *path != '/') {
            ++path;
        }
        const size_t length = (size_t)(path - part);
        if (length == 1U && *part == '.') {
            continue;
        }
        if (length == 2U && part[0] == '.' && part[1] == '.') {
            while (n > 1U && out[--n] != '/') {
                /* Discard the last component without going above root. */
            }
            out[n] = 0;
            continue;
        }
        if (n > 1U) {
            out[n++] = '/';
        }
        if (length >= SCENE_PATH_MAX - n) {
            return -SCENE_ENAMETOOLONG;
        }
        for (size_t i = 0; i < length; ++i) {
            out[n++] = part[i];
        }
        out[n] = 0;
    }
    return 0;
}

const struct scene_file_image *scene_vfs_executable(const char *path) {
    char resolved[SCENE_PATH_MAX];
    return resolve(scene_process_files(), path, resolved) == 0
        ? scene_initramfs_open(archive, resolved, true) : 0;
}

static int user_path(struct scene_files *files, uintptr_t address, char *out) {
    char name[SCENE_PATH_MAX];
    for (size_t i = 0; i < sizeof(name); ++i) {
        if (!scene_space_read(scene_space_current(), address + i, &name[i], 1)) {
            return -SCENE_EFAULT;
        }
        if (name[i] == 0) {
            return resolve(files, name, out);
        }
    }
    return -SCENE_ENAMETOOLONG;
}

static void retain(struct scene_open_file *file) {
    if (file != 0 && file->kind != CONSOLE) {
        ++file->references;
    }
}

static void drop(struct scene_open_file *file) {
    if (file == 0 || file->kind == CONSOLE) {
        return;
    }
    if (file->references == 0) {
        scene_panic("Open file reference underflow");
    }
    if (--file->references != 0) {
        return;
    }
    if (file->kind == PIPE) {
        struct pipe *pipe = file->pipe;
        (void)scene_wait_queue_wake_all(&pipe->readable);
        (void)scene_wait_queue_wake_all(&pipe->writable);
        if (pipe->reader.references != 0 || pipe->writer.references != 0) {
            return;
        }
        if (!scene_heap_free(pipe)) {
            scene_panic("Cannot release pipe");
        }
    } else if (!scene_slab_free(&file_cache, file)) {
        scene_panic("Cannot release open file");
    }
}

void scene_files_init(struct scene_files *files, const struct scene_files *parent) {
    copy_name(files->cwd, parent == 0 ? "/" : parent->cwd);
    for (size_t i = 0; i < SCENE_FD_MAX; ++i) {
        if (parent != 0) {
            files->entries[i] = parent->entries[i];
            retain(files->entries[i]);
        } else {
            files->entries[i] = i == 0 ? &console_in : (i < 3U ? &console_out : 0);
        }
    }
}

void scene_files_release(struct scene_files *files) {
    for (size_t i = 0; i < SCENE_FD_MAX; ++i) {
        drop(files->entries[i]);
        files->entries[i] = 0;
    }
}

bool scene_files_valid_streams(const struct scene_files *files, uint64_t input, uint64_t output) {
    return files != 0 && input < SCENE_FD_MAX && output < SCENE_FD_MAX &&
        files->entries[input] != 0 && files->entries[output] != 0 &&
        (files->entries[input]->flags & 3U) != SCENE_O_WRONLY &&
        (files->entries[output]->flags & 3U) != SCENE_O_RDONLY;
}

bool scene_files_redirect(struct scene_files *files, uint64_t input, uint64_t output) {
    if (!scene_files_valid_streams(files, input, output)) {
        return false;
    }
    struct scene_open_file *in = files->entries[input];
    struct scene_open_file *out = files->entries[output];
    retain(in);
    retain(out);
    for (size_t i = 0; i < SCENE_FD_MAX; ++i) {
        if (i != 2U) {
            drop(files->entries[i]);
            files->entries[i] = 0;
        }
    }
    files->entries[0] = in;
    files->entries[1] = out;
    return true;
}

static int make_pipe(struct scene_files *files, uintptr_t address) {
    int32_t ids[2];
    size_t found = 0;
    for (size_t i = 0; i < SCENE_FD_MAX && found < 2U; ++i) {
        if (files->entries[i] == 0) {
            ids[found++] = (int32_t)i;
        }
    }
    if (found != 2U) {
        return -SCENE_EMFILE;
    }
    struct pipe *pipe = scene_heap_allocate(sizeof(*pipe), _Alignof(struct pipe));
    if (pipe == 0) {
        return -SCENE_ENOMEM;
    }
    if (!scene_space_write(scene_space_current(), address, ids, sizeof(ids))) {
        (void)scene_heap_free(pipe);
        return -SCENE_EFAULT;
    }
    pipe->reader = (struct scene_open_file){
        .kind = PIPE, .references = 1, .flags = SCENE_O_RDONLY, .pipe = pipe
    };
    pipe->writer = (struct scene_open_file){
        .kind = PIPE, .references = 1, .flags = SCENE_O_WRONLY, .pipe = pipe
    };
    pipe->readable = (struct scene_wait_queue){0};
    pipe->writable = (struct scene_wait_queue){0};
    pipe->head = 0;
    pipe->count = 0;
    files->entries[ids[0]] = &pipe->reader;
    files->entries[ids[1]] = &pipe->writer;
    return 0;
}

static bool pipe_ready(void *context) {
    const struct scene_open_file *end = context;
    const struct pipe *pipe = end->pipe;
    return end == &pipe->reader ? pipe->count != 0 || pipe->writer.references == 0 :
        pipe->count < CHUNK || pipe->reader.references == 0;
}

static int64_t pipe_transfer(struct scene_open_file *end, bool write,
    uintptr_t address, size_t size) {
    struct pipe *pipe = end->pipe;
    if (write != (end == &pipe->writer)) {
        return -SCENE_EBADF;
    }
    if (size == 0) {
        return 0;
    }
    /* The caller owns an endpoint for the entire call. A competing reader
     * or writer may win the race between wakeup and excluding preemption. */
    do {
        if (!scene_thread_wait(write ? &pipe->writable : &pipe->readable, pipe_ready, end) ||
            !scene_thread_preempt_disable()) {
            return -SCENE_ECANCELED;
        }
        if (pipe_ready(end)) {
            break;
        }
        (void)scene_thread_preempt_enable();
    } while (true);
    const size_t available = write ? CHUNK - pipe->count : pipe->count;
    const size_t n = size < available ? size : available;
    int64_t result = (int64_t)n;
    uint8_t staging[CHUNK];
    if (write) {
        if (pipe->reader.references == 0) {
            result = -SCENE_EPIPE;
        } else if (!scene_space_read(scene_space_current(), address, staging, n)) {
            result = -SCENE_EFAULT;
        } else {
            for (size_t i = 0; i < n; ++i) {
                pipe->bytes[(pipe->head + pipe->count + i) % CHUNK] = staging[i];
            }
            pipe->count += n;
            (void)scene_wait_queue_wake_all(&pipe->readable);
        }
    } else if (n != 0) {
        for (size_t i = 0; i < n; ++i) {
            staging[i] = pipe->bytes[(pipe->head + i) % CHUNK];
        }
        if (!scene_space_write(scene_space_current(), address, staging, n)) {
            result = -SCENE_EFAULT;
        } else {
            pipe->head = (pipe->head + n) % CHUNK;
            pipe->count -= n;
            (void)scene_wait_queue_wake_all(&pipe->writable);
        }
    }
    (void)scene_thread_preempt_enable();
    return result;
}

static int64_t open_file(struct scene_files *files, uintptr_t address, uint64_t flags) {
    const bool writable = (flags & 3U) != SCENE_O_RDONLY;
    if ((flags & 3U) == 3U || flags > 31U || (!writable && flags != 0)) {
        return -SCENE_EINVAL;
    }
    char path[SCENE_PATH_MAX];
    int error = user_path(files, address, path);
    if (error != 0) {
        return error;
    }
    if (directory(path)) {
        return -SCENE_EISDIR;
    }
    size_t slot = 0;
    while (slot < SCENE_FD_MAX && files->entries[slot] != 0) {
        ++slot;
    }
    if (slot == SCENE_FD_MAX) {
        return -SCENE_EMFILE;
    }
    struct scene_open_file *file = scene_slab_allocate(&file_cache);
    if (file == 0) {
        return -SCENE_ENOMEM;
    }
    file->flags = (uint32_t)flags;
    file->references = 1;
    file->position = 0;
    if (mounted && prefix(path, "/data/")) {
        file->kind = DISK;
        error = scene_fat_open(&volume, path + 6, writable, (flags & SCENE_O_CREAT) != 0,
            (flags & SCENE_O_TRUNC) != 0, &file->file);
        if (error == 0 && (flags & (SCENE_O_CREAT | SCENE_O_TRUNC)) != 0 &&
            scene_block_flush(&disk) != SCENE_BLOCK_OK) {
            error = -SCENE_EIO;
        }
    } else {
        file->kind = ARCHIVE;
        file->image = scene_initramfs_open(archive, path, false);
        if (writable) {
            error = -SCENE_EROFS;
        } else if (file->image == 0) {
            error = -SCENE_ENOENT;
        }
    }
    if (error != 0) {
        drop(file);
        return error;
    }
    files->entries[slot] = file;
    return (int64_t)slot;
}

static int64_t length(struct scene_open_file *file) {
    return file->kind == ARCHIVE ? (int64_t)file->image->size : scene_fat_size(&volume, &file->file);
}

static int64_t seek(struct scene_open_file *file, int64_t delta, uint64_t origin) {
    if (file->kind == CONSOLE || file->kind == PIPE) {
        return -SCENE_ESPIPE;
    }
    const int64_t size = length(file);
    if (size < 0) {
        return size;
    }
    const int64_t base = origin == SCENE_SEEK_SET ? 0 :
        (origin == SCENE_SEEK_CUR ? (int64_t)file->position : size);
    if (origin > SCENE_SEEK_END || delta < -base || delta > size - base) {
        return -SCENE_EINVAL;
    }
    file->position = (uint64_t)(base + delta);
    return base + delta;
}

static int64_t transfer(struct scene_open_file *file, bool write, uintptr_t address, size_t size) {
    const uint32_t access = file->flags & 3U;
    if ((write && access == SCENE_O_RDONLY) || (!write && access == SCENE_O_WRONLY)) {
        return -SCENE_EBADF;
    }
    if (size == 0) {
        return 0;
    }
    uint8_t bytes[CHUNK];
    const size_t count = size < CHUNK ? size : CHUNK;
    int64_t result;
    if (write) {
        if (!scene_space_read(scene_space_current(), address, bytes, count)) {
            return -SCENE_EFAULT;
        }
        if (file->kind == CONSOLE) {
            for (size_t i = 0; i < count; ++i) {
                if (bytes[i] == '\n') {
                    scene_serial_write_char('\r');
                }
                scene_serial_write_char((char)bytes[i]);
            }
            return (int64_t)count;
        }
        if ((file->flags & SCENE_O_APPEND) != 0) {
            const int64_t pos = length(file);
            if (pos < 0) {
                return pos;
            }
            file->position = (uint64_t)pos;
        }
        result = scene_fat_write(&volume, &file->file, file->position, bytes, count);
        if (result > 0 && scene_block_flush(&disk) != SCENE_BLOCK_OK) {
            return -SCENE_EIO;
        }
    } else {
        if (file->kind == CONSOLE) {
            return -SCENE_EAGAIN;
        }
        if (file->kind == ARCHIVE) {
            const size_t left = file->image->size - file->position;
            const size_t n = count < left ? count : left;
            for (size_t i = 0; i < n; ++i) {
                bytes[i] = file->image->bytes[file->position + i];
            }
            result = (int64_t)n;
        } else {
            result = scene_fat_read(&volume, &file->file, file->position, bytes, count);
        }
        if (result > 0 && !scene_space_write(scene_space_current(), address, bytes, (size_t)result)) {
            return -SCENE_EFAULT;
        }
    }
    if (result > 0) {
        file->position += (uint64_t)result;
    }
    return result;
}

static int64_t list(struct scene_files *files, uintptr_t address, size_t index, uintptr_t output) {
    char path[SCENE_PATH_MAX];
    int error = user_path(files, address, path);
    if (error != 0) {
        return error;
    }
    char name[SCENE_NAME_MAX];
    if (same(path, "/")) {
        if (index > (mounted ? 2U : 1U)) {
            return 0;
        }
        copy_name(name, index == 0 ? "bin" : index == 1U && mounted ? "data" : "share");
    } else if (same(path, "/bin") || same(path, "/share")) {
        const bool bin = same(path, "/bin");
        size_t i = 0;
        for (; i < archive->count; ++i) {
            if (prefix(archive->files[i].name, bin ? "bin/" : "share/") && index-- == 0) {
                copy_name(name, archive->files[i].name + (bin ? 4 : 6));
                break;
            }
        }
        if (i == archive->count) {
            return 0;
        }
    } else if (mounted && same(path, "/data")) {
        error = scene_fat_list(&volume, index, name);
        if (error != 0) {
            return error == -SCENE_ENOENT ? 0 : error;
        }
    } else {
        return -SCENE_ENOTDIR;
    }
    size_t n = 1;
    while (name[n - 1U] != 0) {
        ++n;
    }
    return scene_space_write(scene_space_current(), output, name, n) ? 1 : -SCENE_EFAULT;
}

static int64_t dispatch(struct scene_files *files, uint64_t number, uint64_t a,
    uint64_t b, uint64_t c) {
    if (number == SCENE_SYS_OPEN) {
        return open_file(files, a, b);
    }
    if (number == SCENE_SYS_PIPE) {
        return make_pipe(files, a);
    }
    if (number == SCENE_SYS_LIST) {
        return list(files, a, b, c);
    }
    if (number == SCENE_SYS_CHDIR) {
        char path[SCENE_PATH_MAX];
        const int error = user_path(files, a, path);
        if (error != 0 || !directory(path)) {
            return error != 0 ? error : -SCENE_ENOTDIR;
        }
        copy_name(files->cwd, path);
        return 0;
    }
    if (number == SCENE_SYS_GETCWD) {
        size_t n = 1;
        while (files->cwd[n - 1U] != 0) {
            ++n;
        }
        if (n > b) {
            return -SCENE_ENAMETOOLONG;
        }
        return scene_space_write(scene_space_current(), a, files->cwd, n)
            ? (int64_t)n - 1 : -SCENE_EFAULT;
    }
    if (a >= SCENE_FD_MAX || files->entries[a] == 0) {
        return -SCENE_EBADF;
    }
    struct scene_open_file *file = files->entries[a];
    switch (number) {
        case SCENE_SYS_POLL:
            if (file->kind != PIPE) {
                return -SCENE_EINVAL;
            }
            if (file == &file->pipe->reader) {
                return (file->pipe->count != 0 ? SCENE_POLL_READ : 0U) |
                    (file->pipe->writer.references == 0 ? SCENE_POLL_HUP : 0U);
            }
            return file->pipe->reader.references == 0 ? SCENE_POLL_HUP :
                (file->pipe->count < CHUNK ? SCENE_POLL_WRITE : 0U);
        case SCENE_SYS_CLOSE:
            files->entries[a] = 0;
            drop(file);
            return 0;
        case SCENE_SYS_DUP2:
            if (b >= SCENE_FD_MAX) {
                return -SCENE_EBADF;
            }
            if (a != b) {
                retain(file);
                drop(files->entries[b]);
                files->entries[b] = file;
            }
            return (int64_t)b;
        case SCENE_SYS_SEEK:
            return seek(file, (int64_t)b, c);
        case SCENE_SYS_READ:
        case SCENE_SYS_WRITE:
            return transfer(file, number == SCENE_SYS_WRITE, b, c);
        default:
            return -SCENE_ENOSYS;
    }
}

int64_t scene_vfs_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c) {
    struct scene_files *files = scene_process_files();
    if (files == 0 || !scene_thread_preempt_disable()) {
        return -SCENE_EINVAL;
    }
    if ((number == SCENE_SYS_READ || number == SCENE_SYS_WRITE) &&
        a < SCENE_FD_MAX && files->entries[a] != 0 && files->entries[a]->kind == PIPE) {
        struct scene_open_file *end = files->entries[a];
        (void)scene_thread_preempt_enable();
        return pipe_transfer(end, number == SCENE_SYS_WRITE, b, c);
    }
    const int64_t result = dispatch(files, number, a, b, c);
    (void)scene_thread_preempt_enable();
    return result;
}
