/* Write a deterministic uncompressed newc boot filesystem. Read all
 * inputs under one volume revision before opening the private output. */
#include <scene.h>
#include <scene/newc.h>
#include <string.h>

static char listing[SCENE_NEWC_LIST_LIMIT + 1];
static char replacements[SCENE_NEWC_LIST_LIMIT + 1];
static char *targets[SCENE_INITRAMFS_FILES];
static char *sources[SCENE_INITRAMFS_FILES];
static char *directories[SCENE_INITRAMFS_DIRS];
static size_t prefixes[SCENE_INITRAMFS_DIRS];
static size_t folders;
static size_t files;
static char *archive;
static size_t capacity;
static size_t used;
static long revision;

/* Count implicit directories the same way the boot index does. Store
 * slices of the manifest rather than copying or editing path bytes. */
static int add_folder(char *name, size_t bytes) {
    for (size_t i = 0; i < folders; ++i) {
        if (prefixes[i] == bytes && !memcmp(directories[i], name, bytes)) return 0;
    }
    if (folders == SCENE_INITRAMFS_DIRS) return 1;
    directories[folders] = name;
    prefixes[folders++] = bytes;
    return 0;
}

static int prefix(const char *a, const char *b) {
    size_t length = strlen(a);
    return strlen(b) > length && b[length] == '/' && !memcmp(a, b, length);
}

static int add_file(char *name) {
    size_t n = strlen(name);
    if (n >= SCENE_NEWC_NAME_LIMIT || files == SCENE_INITRAMFS_FILES ||
        (!prefix("bin", name) && !prefix("share", name))) return 1;
    size_t start = 0;
    for (size_t i = 0; i <= n; ++i) {
        char c = name[i];
        if (c == '/' || !c) {
            if (i == start || (name[start] == '.' &&
                (i == start + 1 || (i == start + 2 && name[start + 1] == '.')))) return 1;
            if (c && add_folder(name, i)) return 1;
            start = i + 1;
        } else if (c < ' ' || c > '~' || c == '\\') return 1;
    }
    for (size_t i = 0; i < files; ++i) {
        if (!strcmp(name, targets[i]) || prefix(name, targets[i]) || prefix(targets[i], name))
            return 1;
    }
    size_t at = files;
    while (at && strcmp(targets[at - 1], name) > 0) {
        targets[at] = targets[at - 1];
        --at;
    }
    targets[at] = name;
    ++files;
    return 0;
}

static int fetch(const char *path, char *buffer, size_t size) {
    int fd = fs_guarded(revision, SCENE_SYS_OPEN, path, SCENE_O_STABLE);
    if (fd < 0) return 1;
    size_t done = 0;
    while (done < size) {
        long n = read(fd, buffer + done, size - done);
        if (n <= 0) break;
        done += (size_t)n;
    }
    char extra;
    int error = done != size || read(fd, &extra, 1) != 0;
    return close(fd) || error;
}

static int bind_source(const char *name, char *path) {
    size_t i = 0;
    while (i < files && strcmp(targets[i], name)) ++i;
    if (i == files || sources[i]) return 1;
    sources[i] = path;
    return 0;
}

/* Map paths are independent of the current directory. Keep spaces and
 * UTF-8 bytes intact, but never normalize ambiguous path components. */
static int invalid_source(const char *path) {
    if (*path != '/' || strlen(path) >= SCENE_PATH_CAP) return 1;
    const char *start = path + 1;
    for (const char *p = start; ; ++p) {
        if (*p == '/' || !*p) {
            if (p == start || (start[0] == '.' &&
                (p == start + 1 || (p == start + 2 && start[1] == '.')))) return 1;
            if (!*p) return 0;
            start = p + 1;
        } else if (*p == '\\' || (uint8_t)*p < ' ' || *p == 127) return 1;
    }
}

/* Names and sources point into these two buffers until publication.
 * A map alternates destination and source lines without tokenization. */
static int read_list(const char *path, char *buffer, int map) {
    struct scene_stat st;
    if (stat(path, &st) || st.type != SCENE_FILE_REGULAR || !st.size || st.size > SCENE_NEWC_LIST_LIMIT ||
        fetch(path, buffer, st.size)) return 1;
    char *name = 0;
    size_t begin = 0;
    for (size_t i = 0; i <= st.size; ++i) {
        if (i < st.size) {
            if (!buffer[i]) return 1;
            if (buffer[i] != '\n') continue;
            if (i > begin && buffer[i - 1] == '\r') buffer[i - 1] = 0;
        } else if (begin == i) break;
        buffer[i] = 0;
        char *line = buffer + begin;
        if (!*line) return 1;
        if (!map) {
            if (add_file(line)) return 1;
        } else if (!name) {
            name = line;
        } else {
            if (invalid_source(line) || bind_source(name, line)) return 1;
            name = 0;
        }
        begin = i + 1;
    }
    return name != 0;
}

static int manifest(const char *path, int count, char **pairs) {
    if (read_list(path, listing, 0)) return 1;
    size_t i = 0;
    while (i < files && strcmp(targets[i], "bin/init")) ++i;
    if (i == files) return 1;
    if (count == 1) return read_list(pairs[0] + 1, replacements, 1);
    for (int j = 0; j < count; j += 2) {
        if (bind_source(pairs[j], pairs[j + 1])) return 1;
    }
    return 0;
}

static void hex8(char *field, size_t number) {
    for (size_t i = 0; i < 8; ++i) {
        field[7 - i] = "0123456789abcdef"[number & 15U];
        number >>= 4;
    }
}

/* The allocation starts zeroed. Align names and payloads independently.
 * A newc record contains magic followed by thirteen 8-digit hex fields. */
static int record(size_t index, const char *name, const char *path) {
    size_t n = strlen(name) + 1;
    size_t start = (used + 110 + n + 3) & ~(size_t)3;
    if (start > capacity) return 1;
    int executable = prefix("bin", name);
    size_t size = 0;
    if (path) {
        struct scene_stat st;
        if (stat(path, &st) || st.type != SCENE_FILE_REGULAR || st.size > capacity - start)
            return 1;
        size = st.size;
        char *data = archive + start;
        if (fetch(path, data, size)) return 1;
        if (executable && (size < 64 || data[0] != 127 ||
            memcmp(data + 1, "ELF\x02\x01\x01", 6) || (data[16] != 2 && data[16] != 3) ||
            data[17] || data[18] != 62 || data[19])) return 1;
    }
    char *header = archive + used;
    memcpy(header, "070701", 6);
    memset(header + 6, '0', 104);
    hex8(header + 6, index + 1);
    hex8(header + 14, path ? (executable ? 0x81ed : 0x8124) : 0);
    hex8(header + 38, 1);
    hex8(header + 54, size);
    hex8(header + 94, n);
    memcpy(header + 110, name, n);
    used = (start + size + 3) & ~(size_t)3;
    return 0;
}

static int produce(void) {
    capacity = SCENE_REGION_MAX;
    archive = scene_map(capacity);
    if (!archive) return 1;
    for (size_t i = 0; i < files; ++i) {
        char path[SCENE_NEWC_NAME_LIMIT + 1];
        path[0] = '/';
        memcpy(path + 1, targets[i], strlen(targets[i]) + 1);
        if (record(i, targets[i], sources[i] ? sources[i] : path)) {
            puts(targets[i]);
            return 1;
        }
    }
    return record(files, "TRAILER!!!", 0);
}

static int save_archive(const char *target) {
    char path[20];
    memcpy(path, "/data/00000000.MKT", 19);
    int fd = -SCENE_EEXIST;
    for (int i = 0; i < 256 && fd == -SCENE_EEXIST; ++i) {
        hex8(path + 6, (size_t)getpid() * 256 + (size_t)i);
        fd = fs_guarded(revision, SCENE_SYS_OPEN, path, SCENE_O_WRONLY | SCENE_O_CREAT |
            SCENE_O_EXCL | SCENE_O_PRIVATE | SCENE_O_TRACK_REVISION);
    }
    if (fd < 0) return 1;
    if (!write_all(fd, archive, used) && !publish(fd, target)) return 0;
    if (publish(fd, 0)) puts("mkinit cannot discard staging file");
    return 1;
}

int main(int argc, char **argv) {
    int map = argc == 4 && argv[3][0] == '@' && argv[3][1];
    if (argc < 2 || (argc > 2 && !(argc & 1) && !map)) {
        puts("usage  mkinit OUTPUT [LIST [NAME FILE] ...] or mkinit OUTPUT LIST @MAP");
        return 2;
    }
    struct scene_stat st;
    revision = fs_revision();
    if (revision < 0 || stat(argv[1], &st) != -SCENE_ENOENT) {
        puts("mkinit output unavailable");
        return 1;
    }
    if (manifest(argc == 2 ? "/share/sdk/boot.list" : argv[2], argc == 2 ? 0 : argc - 3,
        argc == 2 ? 0 : argv + 3)) {
        puts("mkinit invalid file list or replacement");
        return 2;
    }
    if (produce()) {
        puts("mkinit invalid input or archive too large");
        return 1;
    }
    if (save_archive(argv[1])) {
        puts("mkinit publication failed");
        return 1;
    }
    puts("Created newc boot archive");
    return 0;
}
