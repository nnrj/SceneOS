#include <scene/ahci.h>
#include <scene/ata.h>
#include <scene/console.h>
#include <scene/cpu.h>
#include <scene/fat32.h>
#include <scene/heap.h>
#include <scene/log.h>
#include <scene/memory.h>
#include <scene/serial.h>
#include <scene/slab.h>
#include <scene/thread.h>
#include <scene/vfs.h>
#include <scene/virtio_block.h>

#include "../core/thread_internal.h"

#define CHUNK 4096U

enum file_kind { CONSOLE, ARCHIVE, DISK, PIPE };
struct pipe;

struct scene_open_file {
    enum file_kind kind;
    uint32_t flags;
    uint32_t parent;
    size_t references;
    struct scene_wait_queue offset_waiters;
    bool offset_busy;
    uint64_t position;
    uint64_t revision;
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
    bool reading, writing;
    uint8_t bytes[CHUNK];
};

#if defined(SCENEOS_SHELL_SELF_TEST)
static uint32_t stream_cpus[3];
static size_t live_pipes;

void scene_test_stream_coverage(void) {
    if (live_pipes) {
        scene_panic("Unreleased shell pipes");
    }
    scene_log_u64("Pipe read CPU mask: ", stream_cpus[0]);
    scene_log_u64("Pipe write CPU mask: ", stream_cpus[1]);
    scene_log_u64("Archive read CPU mask: ", stream_cpus[2]);
    scene_log_line("All shell pipes reclaimed");
}
#endif

static struct scene_slab_cache file_cache = SCENE_SLAB_CACHE(struct scene_open_file);
static struct scene_open_file console_in = {.kind = CONSOLE, .flags = SCENE_O_RDONLY};
static struct scene_open_file recovery_in = {.kind = CONSOLE, .flags = SCENE_O_RDONLY};
static struct scene_open_file *serial_input = &console_in;
static struct scene_open_file console_out = {.kind = CONSOLE, .flags = SCENE_O_WRONLY};
static const struct scene_initramfs *archive;
static struct scene_block_device disk;
static struct scene_fat32 volume;
static bool mounted;
static struct scene_files *active_files;
#if defined(SCENEOS_FILES_SELF_TEST)
static uint32_t disk_readers, disk_writers;

void scene_test_disk_coverage(void) {
    scene_log_u64("FAT32 read CPU mask: ", disk_readers);
    scene_log_u64("FAT32 write CPU mask: ", disk_writers);
}
#endif

/* Keep path resolution, revision checks and a complete FAT transaction
 * together even when its owner sleeps for disk completion. A boot caller
 * runs before there are other users of the volume. */
struct volume_waiter {
    struct volume_waiter *next;
    struct scene_wait_queue ready;
    bool granted;
};

static struct volume_waiter *first_waiter, *last_waiter;
static bool volume_busy;

static bool owns_volume(void *context) {
    return ((const struct volume_waiter *)context)->granted;
}

static bool enter_volume(void) {
    const bool worker = scene_thread_can_wait();
    if (!worker && !scene_thread_bootstrap()) {
        return false;
    }
    struct volume_waiter waiter = {0};
    const uint64_t state = scene_condition_lock();
    if (!volume_busy) {
        volume_busy = true;
        scene_condition_unlock(state);
        return true;
    }
    if (!worker) {
        scene_condition_unlock(state);
        return false;
    }
    if (last_waiter) {
        last_waiter->next = &waiter;
    } else {
        first_waiter = &waiter;
    }
    last_waiter = &waiter;
    scene_condition_unlock(state);
    /* An enqueued owner cannot leave its stack or lose its place on cancel. */
    while (!scene_thread_wait(&waiter.ready, owns_volume, &waiter)) {
    }
    return true;
}

static void leave_volume(void) {
    const uint64_t state = scene_condition_lock();
    struct volume_waiter *next = first_waiter;
    if (next) {
        first_waiter = next->next;
        if (!first_waiter) {
            last_waiter = 0;
        }
        next->granted = true;
        (void)scene_wait_queue_wake_one(&next->ready);
    } else {
        volume_busy = false;
    }
    scene_condition_unlock(state);
}

void scene_vfs_init(const struct scene_initramfs *root, enum scene_disk_kind kind) {
    archive = root;
    const char *serial = "SCENEOS-DATA-0001";
    const enum scene_block_result result =
        kind == SCENE_DISK_VIRTIO ? scene_virtio_block_probe(serial, &disk) :
        kind == SCENE_DISK_AHCI ? scene_ahci_probe(serial, &disk) :
        kind == SCENE_DISK_ATA ? scene_ata_probe(serial, &disk) : SCENE_BLOCK_ABSENT;
    mounted = result == SCENE_BLOCK_OK && disk.write && disk.flush && scene_fat_mount(&volume, &disk);
    if (result == SCENE_BLOCK_OK && !mounted) {
        if (kind == SCENE_DISK_VIRTIO) {
            (void)scene_virtio_block_close(&disk);
        } else if (kind == SCENE_DISK_AHCI) {
            (void)scene_ahci_close(&disk);
        }
    }
    scene_log_line(mounted ? "VFS: mounted FAT32 at /data" : "VFS: boot archive only");
}

bool scene_vfs_start(void) {
    if (!mounted) {
        return true;
    }
    if (!scene_block_start(&disk)) {
        return false;
    }
    scene_log_line("VFS: queued disk service ready");
    return true;
}

void scene_vfs_abort_start(void) {
    if (mounted && !scene_block_stop(&disk)) {
        scene_panic("Cannot stop disk after failed init launch");
    }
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

struct resolved {
    uint32_t ancestors[SCENE_PATH_DEPTH + 1U];
    char path[SCENE_PATH_CAP];
    const char *leaf;
    uint32_t parent;
    struct scene_stat status;
    struct scene_fat_info fat;
    bool special; /* A mount point or a final dot/dotdot. */
    bool missing;
};

static bool mount_point(const char *path) {
    return same(path, "/") || same(path, "/bin") || same(path, "/share") ||
        (mounted && same(path, "/data"));
}

static int identify(struct resolved *node) {
    node->special = mount_point(node->path);
    if (node->special) {
        const bool data = same(node->path, "/data");
        node->status = (struct scene_stat){0, SCENE_FILE_DIRECTORY,
            data ? 0 : SCENE_FILE_READ_ONLY};
        node->fat.cluster = data ? volume.root : 0;
        return 0;
    }
    if (node->parent != 0) {
        const int error = scene_fat_lookup(&volume, node->parent, node->leaf, &node->fat);
        if (error != 0) {
            return error;
        }
        node->status = (struct scene_stat){node->fat.size,
            node->fat.directory ? SCENE_FILE_DIRECTORY : SCENE_FILE_REGULAR,
            node->fat.read_only ? SCENE_FILE_READ_ONLY : 0};
        return 0;
    }
    const struct scene_archive_node *entry = scene_initramfs_lookup(archive, node->path);
    if (!entry) {
        return -SCENE_ENOENT;
    }
    node->fat.cluster = 0;
    if (!entry->slot) {
        node->status = (struct scene_stat){0, SCENE_FILE_DIRECTORY, SCENE_FILE_READ_ONLY};
        return 0;
    }
    const size_t slot = entry->slot - 1U;
    const uint32_t executable = archive->files[slot].executable ? SCENE_FILE_EXECUTABLE : 0;
    node->status = (struct scene_stat){archive->files[slot].image.size, SCENE_FILE_REGULAR,
        SCENE_FILE_READ_ONLY | executable};
    return 0;
}

enum walk_mode { EXISTING, FILE_TARGET, DIRECTORY_TARGET };

/* Every component before a slash must exist as a directory, including the
 * one preceding "..". The stack contains only verified ancestors. Each
 * additional level occupies at least two bytes of the canonical path. */
static int resolve(const struct scene_files *files, const char *path, enum walk_mode mode,
        struct resolved *node) {
    if (path[0] == 0) {
        return -SCENE_ENOENT;
    }
    struct ancestor {
        uint32_t cluster;
        uint32_t length;
        uint32_t flags;
    } stack[SCENE_PATH_DEPTH + 1U] = {{0, 1, SCENE_FILE_READ_ONLY}};
    size_t depth = 0;
    memset(node->ancestors, 0, sizeof(node->ancestors));
    node->missing = false;
    node->path[0] = '/';
    node->path[1] = 0;
    const char *part = files != 0 && path[0] != '/' ? files->cwd : path;
    const char *relative = part == path ? 0 : path;
    for (;;) {
        while (*part == '/') {
            ++part;
        }
        if (*part == 0) {
            if (relative != 0) {
                part = relative;
                relative = 0;
                continue;
            }
            node->special = true;
            node->parent = 0;
            node->leaf = 0;
            node->fat.cluster = stack[depth].cluster;
            node->status = (struct scene_stat){0, SCENE_FILE_DIRECTORY, stack[depth].flags};
            return 0;
        }
        const char *begin = part;
        while (*part && *part != '/') {
            ++part;
        }
        const size_t length = (size_t)(part - begin);
        if (length == 1U && *begin == '.') {
            continue;
        }
        if (length == 2U && begin[0] == '.' && begin[1] == '.') {
            if (depth > 0) {
                node->ancestors[depth] = 0;
                --depth;
                node->path[stack[depth].length] = 0;
            }
            continue;
        }
        size_t n = stack[depth].length;
        if (n > 1U) {
            node->path[n++] = '/';
        }
        if (depth == SCENE_PATH_DEPTH || length >= SCENE_PATH_CAP - n) {
            return -SCENE_ENAMETOOLONG;
        }
        node->parent = stack[depth].cluster;
        node->leaf = node->path + n;
        memcpy(node->path + n, begin, length);
        n += length;
        node->path[n] = 0;
        const char *tail = part;
        while (*tail == '/') {
            ++tail;
        }
        const bool last = relative == 0 && *tail == 0;
        const int error = identify(node);
        if (error == -SCENE_ENOENT && last && mode != EXISTING &&
            (mode == DIRECTORY_TARGET || *part == 0)) {
            node->missing = true;
            node->status = (struct scene_stat){0};
            return 0;
        }
        if (error != 0) {
            return error;
        }
        if ((!last || *part == '/') && node->status.type != SCENE_FILE_DIRECTORY) {
            return -SCENE_ENOTDIR;
        }
        if (node->status.type == SCENE_FILE_DIRECTORY) {
            node->ancestors[depth + 1U] = node->fat.cluster;
        }
        if (last) {
            return 0;
        }
        if (node->fat.cluster != 0) {
            for (size_t i = 1; i <= depth; ++i) {
                if (stack[i].cluster == node->fat.cluster) {
                    return -SCENE_EIO;
                }
            }
        }
        stack[++depth] = (struct ancestor){node->fat.cluster, (uint32_t)n, node->status.flags};
    }
}

const struct scene_file_image *scene_vfs_executable(const char *path) {
    struct resolved node;
    if (!enter_volume()) {
        return 0;
    }
    const struct scene_file_image *file = resolve(scene_process_files(), path, EXISTING, &node) == 0
        ? scene_initramfs_open(archive, node.path, true) : 0;
    leave_volume();
    return file;
}

static int user_path(struct scene_files *files, uintptr_t address, enum walk_mode mode,
        struct resolved *node) {
    char name[SCENE_PATH_CAP];
    for (size_t i = 0; i < sizeof(name); ++i) {
        if (!scene_space_read(scene_space_current(), address + i, &name[i], 1)) {
            return -SCENE_EFAULT;
        }
        if (name[i] == 0) {
            return resolve(files, name, mode, node);
        }
    }
    return -SCENE_ENAMETOOLONG;
}

/* Only the BSP installs and removes descriptors. Pipe peers inspect the
 * reference counts for EOF and EPIPE on other CPUs under the wait lock. */
static void retain(struct scene_open_file *file) {
    if (file != 0 && file->kind != CONSOLE) {
        const uint64_t state = scene_condition_lock();
        ++file->references;
        scene_condition_unlock(state);
    }
}

static void drop(struct scene_open_file *file) {
    if (file == 0 || file->kind == CONSOLE) {
        return;
    }
    const uint64_t state = scene_condition_lock();
    if (!file->references) {
        scene_panic("Open file reference underflow");
    }
    if (--file->references) {
        scene_condition_unlock(state);
        return;
    }
    if (file->kind == PIPE) {
        struct pipe *pipe = file->pipe;
        (void)scene_wait_queue_wake_all(&pipe->readable);
        (void)scene_wait_queue_wake_all(&pipe->writable);
        const bool release = !pipe->reader.references && !pipe->writer.references;
        scene_condition_unlock(state);
        if (!release) {
            return;
        }
        if (pipe->reading || pipe->writing || !scene_heap_free(pipe)) {
            scene_panic("Cannot release pipe");
        }
#if defined(SCENEOS_SHELL_SELF_TEST)
        --live_pipes;
#endif
    } else {
        scene_condition_unlock(state);
        if (file->offset_busy || !scene_slab_free(&file_cache, file)) {
            scene_panic("Cannot release open file");
        }
    }
}

void scene_files_init(struct scene_files *files, const struct scene_files *parent) {
    files->next = active_files;
    active_files = files;
    if (parent != 0) {
        memcpy(files->cwd_clusters, parent->cwd_clusters, sizeof(files->cwd_clusters));
    } else {
        memset(files->cwd_clusters, 0, sizeof(files->cwd_clusters));
    }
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

bool scene_vfs_recover_console(void) {
    struct scene_files *files = scene_process_files();
    if (!files || files->entries[0] != serial_input) {
        return false;
    }
    if (serial_input == &recovery_in) {
        return true;
    }
    /* Do not activate inherited copies in the GUI or other services. Their
     * original input keeps returning EAGAIN, including through dup2. */
    serial_input = &recovery_in;
    if (!scene_console_start()) {
        serial_input = &console_in;
        return false;
    }
    files->entries[0] = serial_input;
    scene_log_line("Recovery console: COM1 input on IRQ 4");
    return true;
}

void scene_files_release(struct scene_files *files) {
    struct scene_files **link = &active_files;
    while (*link != 0 && *link != files) {
        link = &(*link)->next;
    }
    if (*link == 0) {
        scene_panic("Unregistered descriptor table");
    }
    *link = files->next;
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
    pipe->reading = pipe->writing = false;
#if defined(SCENEOS_SHELL_SELF_TEST)
    ++live_pipes;
#endif
    pipe->head = 0;
    pipe->count = 0;
    files->entries[ids[0]] = &pipe->reader;
    files->entries[ids[1]] = &pipe->writer;
    return 0;
}

/* One reader and one writer may reserve disjoint parts of the ring. The
 * count includes reserved input and excludes uncommitted output. Advancing
 * head and decrementing count together leaves the producer tail unchanged.
 * Each caller retains its descriptor through any wait and user copy. */
struct reservation {
    struct scene_open_file *end;
    size_t size;
    size_t start;
    int error;
};

static bool reserve_pipe(void *context) {
    struct reservation *r = context;
    struct pipe *pipe = r->end->pipe;
    if (r->end == &pipe->writer) {
        if (!pipe->reader.references) {
            r->error = -SCENE_EPIPE;
            return true;
        }
        if (pipe->writing || pipe->count == CHUNK) {
            return false;
        }
        pipe->writing = true;
        r->start = (pipe->head + pipe->count) % CHUNK;
        if (r->size > CHUNK - pipe->count) {
            r->size = CHUNK - pipe->count;
        }
    } else {
        if (pipe->reading || (!pipe->count && pipe->writer.references)) {
            return false;
        }
        if (r->size > pipe->count) {
            r->size = pipe->count;
        }
        pipe->reading = r->size != 0;
        r->start = pipe->head;
    }
    return true;
}

static int64_t pipe_poll(const struct scene_open_file *end) {
    const struct pipe *pipe = end->pipe;
    const uint64_t state = scene_condition_lock();
    const unsigned result = end == &pipe->reader ?
        ((!pipe->reading && pipe->count ? SCENE_POLL_READ : 0U) |
            (!pipe->writer.references ? SCENE_POLL_HUP : 0U)) :
        (!pipe->reader.references ? SCENE_POLL_HUP :
            (!pipe->writing && pipe->count < CHUNK ? SCENE_POLL_WRITE : 0U));
    scene_condition_unlock(state);
    return result;
}

static int64_t pipe_transfer(struct scene_open_file *end, bool write,
    uintptr_t address, size_t size) {
    struct pipe *pipe = end->pipe;
    if (write != (end == &pipe->writer)) {
        return -SCENE_EBADF;
    }
    if (!size) {
        return 0;
    }
    struct reservation r = {.end = end, .size = size};
    if (!scene_thread_wait(write ? &pipe->writable : &pipe->readable, reserve_pipe, &r)) {
        return -SCENE_ECANCELED;
    }
    if (r.error || !r.size) {
        return r.error;
    }
    uint8_t staging[CHUNK];
    const size_t first = r.size < CHUNK - r.start ? r.size : CHUNK - r.start;
    if (write) {
        if (scene_space_read(scene_space_current(), address, staging, r.size)) {
            memcpy(pipe->bytes + r.start, staging, first);
            memcpy(pipe->bytes, staging + first, r.size - first);
        } else {
            r.error = -SCENE_EFAULT;
        }
    } else {
        memcpy(staging, pipe->bytes + r.start, first);
        memcpy(staging + first, pipe->bytes, r.size - first);
        if (!scene_space_write(scene_space_current(), address, staging, r.size)) {
            r.error = -SCENE_EFAULT;
        }
    }

    const uint64_t state = scene_condition_lock();
    if (write) {
        pipe->writing = false;
        if (!pipe->reader.references) {
            r.error = -SCENE_EPIPE;
        }
        if (!r.error) {
            pipe->count += r.size;
        }
    } else {
        pipe->reading = false;
        if (!r.error) {
            pipe->head = (pipe->head + r.size) % CHUNK;
            pipe->count -= r.size;
        }
    }
#if defined(SCENEOS_SHELL_SELF_TEST)
    if (!r.error) {
        stream_cpus[write ? 1 : 0] |= UINT32_C(1) << scene_cpu_current();
    }
#endif
    /* Even a failed copy releases a reservation to another waiter. */
    (void)scene_wait_queue_wake_all(&pipe->readable);
    (void)scene_wait_queue_wake_all(&pipe->writable);
    scene_condition_unlock(state);
    return r.error ? r.error : (int64_t)r.size;
}

/* A stable reader can coexist with ordinary readers. Compare entries by
 * their physical location, including handles opened through short aliases. */
static bool conflicting_open_locked(const struct scene_fat_info *info, uint64_t flags) {
    for (const struct scene_files *f = active_files; f; f = f->next) {
        for (size_t i = 0; i < SCENE_FD_MAX; ++i) {
            const struct scene_open_file *file = f->entries[i];
            if (!file || file->kind != DISK || file->file.sector != info->file.sector ||
                file->file.offset != info->file.offset) {
                continue;
            }
            if ((file->flags & SCENE_O_PRIVATE) ||
                ((file->flags & SCENE_O_STABLE) && (flags & 3U)) ||
                ((flags & SCENE_O_STABLE) && (file->flags & 3U))) {
                return true;
            }
        }
    }
    return false;
}

/* Creation and exit still edit active_files with BSP scheduling excluded.
 * Never retain an iterator across a wait or a scheduling point. */
static bool conflicting_open(const struct scene_fat_info *info, uint64_t flags) {
    if (!scene_thread_preempt_disable()) {
        return true;
    }
    const bool conflict = conflicting_open_locked(info, flags);
    (void)scene_thread_preempt_enable();
    return conflict;
}

/* Validators share the volume critical section with mutations, including
 * local AP writes. A cookie denotes one observed directory and is never
 * reused during a mount. Eviction can cause a conservative retry only. */
struct directory_stamp {
    uint32_t cluster;
    int64_t cookie;
};

static struct directory_stamp stamps[128];
static int64_t last_cookie;
static size_t next_stamp;

static void invalidate_directory(uint32_t cluster) {
    for (size_t i = 0; i < sizeof(stamps) / sizeof(stamps[0]); ++i) {
        if (stamps[i].cluster == cluster) {
            stamps[i].cluster = 0;
        }
    }
}

static void changed_since(uint64_t previous, uint32_t parent) {
    if (previous != volume.revision) {
        invalidate_directory(parent);
    }
}

static int64_t directory_revision(struct scene_files *files, uintptr_t address) {
    if (volume.failed || volume.revision > INT64_MAX) {
        return -SCENE_EIO;
    }
    struct resolved node;
    const int error = user_path(files, address, EXISTING, &node);
    if (error) {
        return error;
    }
    if (node.status.type != SCENE_FILE_DIRECTORY) {
        return -SCENE_ENOTDIR;
    }
    const uint32_t cluster = node.fat.cluster;
    if (!cluster) {
        return 0;
    }
    size_t free_slot = SIZE_MAX;
    for (size_t i = 0; i < sizeof(stamps) / sizeof(stamps[0]); ++i) {
        if (stamps[i].cluster == cluster) {
            return stamps[i].cookie;
        }
        if (!stamps[i].cluster) {
            free_slot = i;
        }
    }
    if (last_cookie == INT64_MAX) {
        return -SCENE_EIO;
    }
    if (free_slot == SIZE_MAX) {
        free_slot = next_stamp;
        next_stamp = (next_stamp + 1) % (sizeof(stamps) / sizeof(stamps[0]));
    }
    stamps[free_slot] = (struct directory_stamp){cluster, ++last_cookie};
    return last_cookie;
}

static int64_t open_file(struct scene_files *files, uintptr_t address, uint64_t flags) {
    const bool writable = (flags & 3U) != SCENE_O_RDONLY;
    const bool tracked = (flags & SCENE_O_TRACK_REVISION) != 0;
    if ((flags & 3U) == 3U ||
        ((flags & ~(UINT64_C(127) | SCENE_O_TRACK_REVISION)) && flags != SCENE_O_STABLE) ||
        (tracked && !(flags & SCENE_O_PRIVATE) &&
            flags != (SCENE_O_RDWR | SCENE_O_TRACK_REVISION)) ||
        (!writable && flags != 0 && flags != SCENE_O_STABLE) ||
        ((flags & SCENE_O_PRIVATE) != 0 && (flags & SCENE_O_EXCL) == 0) ||
        ((flags & SCENE_O_EXCL) != 0 && (flags & SCENE_O_CREAT) == 0)) {
        return -SCENE_EINVAL;
    }
    if (tracked && volume.revision > INT64_MAX) {
        return -SCENE_EIO;
    }
    struct resolved node;
    int error = user_path(files, address, (flags & SCENE_O_CREAT) ? FILE_TARGET : EXISTING, &node);
    if (error != 0) {
        return error;
    }
    if ((flags & SCENE_O_EXCL) != 0 && !node.missing) {
        return -SCENE_EEXIST;
    }
    if (node.status.type == SCENE_FILE_DIRECTORY) {
        return -SCENE_EISDIR;
    }
    if (node.parent != 0 && !node.missing && conflicting_open(&node.fat, flags)) {
        return -SCENE_EBUSY;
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
    file->parent = node.parent;
    file->flags = (uint32_t)flags;
    file->references = 1;
    file->offset_waiters = (struct scene_wait_queue){0};
    file->offset_busy = false;
    file->position = 0;
    if (node.parent != 0) {
        file->kind = DISK;
        const uint64_t previous = volume.revision;
        error = scene_fat_open(&volume, node.parent, node.leaf, writable, node.missing,
            (flags & SCENE_O_TRUNC) != 0, &file->file);
        changed_since(previous, node.parent);
    } else {
        file->kind = ARCHIVE;
        file->image = scene_initramfs_open(archive, node.path, false);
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
    file->revision = tracked ? volume.revision : 0;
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
        const bool tracked = (file->flags & SCENE_O_TRACK_REVISION) != 0;
        if (tracked && volume.revision > INT64_MAX) {
            return -SCENE_EIO;
        }
        if (tracked && file->revision != volume.revision) {
            return -SCENE_EAGAIN;
        }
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
        const uint64_t previous = volume.revision;
        result = scene_fat_write(&volume, &file->file, file->position, bytes, count);
        changed_since(previous, file->parent);
        /* Still in the same VFS critical section. Only the staging
         * descriptor's own commits may advance its accepted revision. */
        if (tracked && result > 0) {
            file->revision = volume.revision;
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

static int64_t list(struct scene_files *files, uintptr_t address, size_t index, uintptr_t output,
        size_t capacity, bool legacy) {
    struct resolved node;
    int error = user_path(files, address, EXISTING, &node);
    if (error != 0) {
        return error;
    }
    const char *path = node.path;
    if (node.status.type != SCENE_FILE_DIRECTORY) {
        return -SCENE_ENOTDIR;
    }
    char name[SCENE_FILENAME_CAP];
    if (same(path, "/")) {
        if (index > (mounted ? 2U : 1U)) {
            return 0;
        }
        copy_name(name, index == 0 ? "bin" : index == 1U && mounted ? "data" : "share");
    } else if (!node.fat.cluster) {
        if (!scene_initramfs_child(archive, path, index, name)) {
            return 0;
        }
    } else {
        error = scene_fat_list(&volume, node.fat.cluster, index, name,
            capacity < sizeof(name) ? capacity : sizeof(name), legacy);
        if (error != 0) {
            return error == -SCENE_ENOENT ? 0 : error;
        }
    }
    size_t n = 1;
    while (name[n - 1U] != 0) {
        ++n;
    }
    if (n > capacity) {
        return -SCENE_ENAMETOOLONG;
    }
    return scene_space_write(scene_space_current(), output, name, n) ? 1 : -SCENE_EFAULT;
}

/* Match the ordering used by LIST_EX, skipping metadata, dots and aliases.
 * The FAT walker already counts logical entries during its single lookup. */
static int64_t directory_index(struct scene_files *files, uintptr_t path, uint64_t revision) {
    if (volume.failed || volume.revision > INT64_MAX) {
        return -SCENE_EIO;
    }
    if (revision != volume.revision) {
        return -SCENE_EAGAIN;
    }
    struct resolved node;
    const int error = user_path(files, path, EXISTING, &node);
    if (error) {
        return error;
    }
    if (node.special) {
        if (same(node.path, "/bin")) {
            return 0;
        }
        if (same(node.path, "/share")) {
            return mounted ? 2 : 1;
        }
        if (same(node.path, "/data")) {
            return 1;
        }
        return -SCENE_EINVAL;
    }
    if (node.parent) {
        return node.fat.index;
    }
    const struct scene_archive_node *entry = scene_initramfs_lookup(archive, node.path);
    return entry ? (int64_t)entry->ordinal : -SCENE_ENOENT;
}

static bool contains_cluster(const uint32_t *clusters, uint32_t cluster) {
    for (size_t i = 0; i <= SCENE_PATH_DEPTH; ++i) {
        if (clusters[i] == cluster) {
            return true;
        }
    }
    return false;
}

/* Paths can have different spelling. Match the actual directory cluster or
 * short entry, including inherited and duplicated references in other tasks. */
static bool referenced_locked(const struct scene_fat_info *info, const struct scene_open_file *except) {
    for (const struct scene_files *f = active_files; f != 0; f = f->next) {
        if (info->directory) {
            if (contains_cluster(f->cwd_clusters, info->cluster)) {
                return true;
            }
            continue;
        }
        for (size_t i = 0; i < SCENE_FD_MAX; ++i) {
            const struct scene_open_file *file = f->entries[i];
            if (file != 0 && file != except && file->kind == DISK &&
                file->file.sector == info->file.sector && file->file.offset == info->file.offset) {
                return true;
            }
        }
    }
    return false;
}

static bool referenced(const struct scene_fat_info *info, const struct scene_open_file *except) {
    if (!scene_thread_preempt_disable()) {
        return true;
    }
    const bool held = referenced_locked(info, except);
    (void)scene_thread_preempt_enable();
    return held;
}

static int rename_to(struct scene_files *files, uint32_t parent,
        const struct scene_fat_info *source, uintptr_t target, struct scene_open_file *except) {
    struct resolved dest;
    int error = user_path(files, target, FILE_TARGET, &dest);
    if (error != 0) {
        return error;
    }
    if (dest.special) {
        return -SCENE_EBUSY;
    }
    if (dest.parent == 0) {
        return -SCENE_EROFS;
    }
    if (!dest.missing) {
        return source->file.sector == dest.fat.file.sector &&
            source->file.offset == dest.fat.file.offset ? 0 : -SCENE_EEXIST;
    }
    if (source->directory && contains_cluster(dest.ancestors, source->cluster)) {
        return -SCENE_EINVAL;
    }
    if (referenced(source, except)) {
        return -SCENE_EBUSY;
    }
    const uint64_t previous = volume.revision;
    error = scene_fat_rename(&volume, parent, source, dest.parent, dest.leaf);
    if (previous != volume.revision && source->directory) {
        /* Descendant paths and open children can cross arbitrary parents. */
        memset(stamps, 0, sizeof(stamps));
    } else {
        changed_since(previous, parent);
        changed_since(previous, dest.parent);
    }
    return error;
}

/* Publish or discard a private O_EXCL creation in one operation. A failed
 * publication keeps the fd valid for cleanup without a close/unlink race. */
static int publish(struct scene_files *files, size_t slot, uintptr_t target) {
    struct scene_open_file *file = files->entries[slot];
    if (file->kind != DISK || (file->flags & SCENE_O_PRIVATE) == 0) {
        return -SCENE_EBADF;
    }
    if (file->references != 1) {
        return -SCENE_EBUSY;
    }
    /* Discard by handle remains valid even after a conflict. */
    if (target && (file->flags & SCENE_O_TRACK_REVISION) && volume.revision > INT64_MAX) {
        return -SCENE_EIO;
    }
    if (target && (file->flags & SCENE_O_TRACK_REVISION) && file->revision != volume.revision) {
        return -SCENE_EAGAIN;
    }
    struct scene_fat_info info;
    int error = scene_fat_fstat(&volume, file->parent, file->file, &info);
    if (error != 0) {
        return error;
    }
    if (target != 0) {
        error = rename_to(files, file->parent, &info, target, file);
    } else {
        const uint64_t previous = volume.revision;
        error = referenced(&info, file) ? -SCENE_EBUSY :
            scene_fat_remove(&volume, file->parent, &info);
        changed_since(previous, file->parent);
    }
    if (error == 0) {
        files->entries[slot] = 0;
        drop(file);
    }
    return error;
}

static int path_operation(struct scene_files *files, uint64_t number, uintptr_t address,
        uintptr_t output) {
    struct resolved node;
    const bool make = number == SCENE_SYS_MKDIR;
    int error = user_path(files, address, make ? DIRECTORY_TARGET : EXISTING, &node);
    if (error != 0) {
        return error;
    }
    if (number == SCENE_SYS_STAT) {
        return scene_space_write(scene_space_current(), output, &node.status, sizeof(node.status))
            ? 0 : -SCENE_EFAULT;
    }
    if (number == SCENE_SYS_CHDIR) {
        if (node.status.type != SCENE_FILE_DIRECTORY) {
            return -SCENE_ENOTDIR;
        }
        copy_name(files->cwd, node.path);
        memcpy(files->cwd_clusters, node.ancestors, sizeof(files->cwd_clusters));
        return 0;
    }
    if (make && !node.missing) {
        return -SCENE_EEXIST;
    }
    if (node.special) {
        return -SCENE_EBUSY;
    }
    if (node.parent == 0) {
        return -SCENE_EROFS;
    }
    if (number == SCENE_SYS_RENAME) {
        return rename_to(files, node.parent, &node.fat, output, 0);
    }
    const uint64_t previous = volume.revision;
    if (make) {
        error = scene_fat_mkdir(&volume, node.parent, node.leaf);
    } else {
        if ((number == SCENE_SYS_RMDIR) != node.fat.directory) {
            return node.fat.directory ? -SCENE_EISDIR : -SCENE_ENOTDIR;
        }
        if (referenced(&node.fat, 0)) {
            return -SCENE_EBUSY;
        }
        error = scene_fat_remove(&volume, node.parent, &node.fat);
        if (node.fat.directory) {
            changed_since(previous, node.fat.cluster);
        }
    }
    changed_since(previous, node.parent);
    return error;
}

static int64_t dispatch(struct scene_files *files, uint64_t number, uint64_t a,
    uint64_t b, uint64_t c, uint64_t d) {
    /* The comparison, path walks and action share the VFS critical section.
     * Guarding only stat() would still allow reuse of a directory slot. */
    if (number == SCENE_SYS_FS_REVISION || number == SCENE_SYS_FS_GUARDED) {
        if (volume.failed || volume.revision > INT64_MAX) {
            return -SCENE_EIO;
        }
        if (number == SCENE_SYS_FS_REVISION) {
            return (a | b | c | d) != 0 ? -SCENE_EINVAL : (int64_t)volume.revision;
        }
        if (a != volume.revision) {
            return -SCENE_EAGAIN;
        }
        if (b == SCENE_SYS_OPEN) {
            return open_file(files, c, d);
        }
        if (b == SCENE_SYS_RENAME || (!d && (b == SCENE_SYS_CHDIR || b == SCENE_SYS_MKDIR ||
                b == SCENE_SYS_UNLINK || b == SCENE_SYS_RMDIR))) {
            return path_operation(files, b, c, d);
        }
        return -SCENE_EINVAL;
    }
    if (number == SCENE_SYS_DIR_REVISION) {
        return (b | c | d) ? -SCENE_EINVAL : directory_revision(files, a);
    }
    if (number == SCENE_SYS_DIR_INDEX) {
        return c || d ? -SCENE_EINVAL : directory_index(files, a, b);
    }
    if (number == SCENE_SYS_OPEN) {
        return open_file(files, a, b);
    }
    if (number == SCENE_SYS_PIPE) {
        return make_pipe(files, a);
    }
    if (number == SCENE_SYS_LIST || number == SCENE_SYS_LIST_EX) {
        const bool legacy = number == SCENE_SYS_LIST;
        return list(files, a, b, c, legacy ? SCENE_NAME_MAX : d, legacy);
    }
    if (number == SCENE_SYS_CHDIR || number == SCENE_SYS_STAT || number == SCENE_SYS_MKDIR ||
        number == SCENE_SYS_UNLINK || number == SCENE_SYS_RMDIR || number == SCENE_SYS_RENAME) {
        return path_operation(files, number, a, b);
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
        case SCENE_SYS_PUBLISH:
            return publish(files, a, b);
        case SCENE_SYS_POLL:
            return -SCENE_EINVAL;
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

/* Duplicated and inherited descriptors share an offset. Reserve it before
 * copying or seeking. Never keep the condition lock across a user copy. */
static bool reserve_offset(void *context) {
    struct scene_open_file *file = context;
    if (file->offset_busy) {
        return false;
    }
    file->offset_busy = true;
    return true;
}

static int64_t archive_io(struct scene_open_file *file, uint64_t number, uint64_t b, uint64_t c) {
    if (number == SCENE_SYS_WRITE) {
        return -SCENE_EBADF;
    }
    if (!scene_thread_wait(&file->offset_waiters, reserve_offset, file)) {
        return -SCENE_ECANCELED;
    }
    const int64_t result = number == SCENE_SYS_SEEK ? seek(file, (int64_t)b, c) :
        transfer(file, false, b, c);
    const uint64_t state = scene_condition_lock();
    file->offset_busy = false;
#if defined(SCENEOS_SHELL_SELF_TEST)
    if (number == SCENE_SYS_READ && result > 0) {
        stream_cpus[2] |= UINT32_C(1) << scene_cpu_current();
    }
#endif
    (void)scene_wait_queue_wake_one(&file->offset_waiters);
    scene_condition_unlock(state);
    return result;
}

static bool local_stream(const struct scene_open_file *file, uint64_t number) {
    if (!file) {
        return false;
    }
    const bool io = number == SCENE_SYS_READ || number == SCENE_SYS_WRITE;
    return (file->kind == PIPE && (io || number == SCENE_SYS_POLL)) ||
        ((file->kind == ARCHIVE || file->kind == DISK) && (io || number == SCENE_SYS_SEEK));
}

bool scene_vfs_local(uint64_t number, uint64_t fd) {
    struct scene_files *files = scene_process_files();
    return files && fd < SCENE_FD_MAX && local_stream(files->entries[fd], number);
}

int64_t scene_vfs_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    struct scene_files *files = scene_process_files();
    if (!files) {
        return -SCENE_EINVAL;
    }
    struct scene_open_file *file = a < SCENE_FD_MAX ? files->entries[a] : 0;
    if (local_stream(file, number)) {
        if (file->kind == DISK) {
            /* The descriptor keeps this object alive. Volume ownership
             * covers both the shared position and the entire transaction. */
            if (!enter_volume()) {
                return -SCENE_ECANCELED;
            }
            const int64_t result = number == SCENE_SYS_SEEK ? seek(file, (int64_t)b, c) :
                transfer(file, number == SCENE_SYS_WRITE, b, c);
#if defined(SCENEOS_FILES_SELF_TEST)
            if (result > 0 && number == SCENE_SYS_READ) {
                disk_readers |= UINT32_C(1) << scene_cpu_current();
            }
            if (result > 0 && number == SCENE_SYS_WRITE) {
                disk_writers |= UINT32_C(1) << scene_cpu_current();
            }
#endif
            leave_volume();
            return result;
        }
        if (file->kind == ARCHIVE) {
            return archive_io(file, number, b, c);
        }
        return number == SCENE_SYS_POLL ? pipe_poll(file) :
            pipe_transfer(file, number == SCENE_SYS_WRITE, b, c);
    }
    if (scene_cpu_current()) {
        scene_panic("VFS call on wrong CPU");
    }
    if (number == SCENE_SYS_READ && file == serial_input) {
        return scene_console_read(b, c);
    }
    /* Descriptor edits never sleep. In particular a console writer or
     * the last pipe closer must be able to progress while the disk waits. */
    if (number == SCENE_SYS_PIPE || number == SCENE_SYS_DUP2 || number == SCENE_SYS_CLOSE ||
        number == SCENE_SYS_POLL || number == SCENE_SYS_GETCWD ||
        (file && file->kind == CONSOLE && (number == SCENE_SYS_READ || number == SCENE_SYS_WRITE))) {
        if (!scene_thread_preempt_disable()) {
            return -SCENE_EINVAL;
        }
        const int64_t result = dispatch(files, number, a, b, c, d);
        (void)scene_thread_preempt_enable();
        return result;
    }
    if (!enter_volume()) {
        return -SCENE_ECANCELED;
    }
    const int64_t result = dispatch(files, number, a, b, c, d);
    leave_volume();
    return result;
}
