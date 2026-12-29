#include "package.h"

static size_t location(char path[128], const char *name) {
    if (!package_name(name, false) && !package_name(name, true)) {
        fail("invalid package name", name);
    }
    const size_t n = strlen(name);
    memcpy(path, STORE "/", sizeof(STORE));
    memcpy(path + sizeof(STORE), name, n + 1);
    return sizeof(STORE) + n;
}

static void hex(char *p, uint32_t n) {
    for (size_t i = 0; i < 8; ++i) {
        p[7 - i] = "0123456789ABCDEF"[n & 15U];
        n >>= 4;
    }
}

void record_path(char path[128], const char *name, uint32_t number) {
    size_t n = location(path, name);
    path[n++] = '/';
    hex(path + n, number);
    memcpy(path + n + 8, ".SPK", 5);
}

static void directory(const char *path) {
    const int status = mkdir(path);
    struct scene_stat info;
    if (status && (status != -SCENE_EEXIST || stat(path, &info) ||
        info.type != SCENE_FILE_DIRECTORY)) {
        fail("store directory", path);
    }
}

void make_store(const char *name) {
    char path[128];
    location(path, name);
    directory(STORE);
    directory(path);
}

static void number(uint32_t n) {
    char digits[10];
    size_t i = sizeof(digits);
    do {
        digits[--i] = (char)('0' + n % 10U);
        n /= 10;
    } while (n);
    (void)write_all(1, digits + i, sizeof(digits) - i);
}

static void show(const char *name, uint32_t version) {
    (void)write_all(1, name, strlen(name));
    (void)write_all(1, " ", 1);
    number(version);
    (void)write_all(1, "\n", 1);
}

void print_record(const struct package *p) {
    show(p->name, p->version);
}

/* pkg run/deps use optimistic directory reads. Remember the parent before
 * looking up any names, so an absent optional runtime cannot appear during
 * resolution unnoticed. Check all inputs again after the last package read. */
static struct {
    size_t count;
    struct {
        char path[128];
        int64_t stamp;
    } observed[MODULE_LIMIT + 1U];
} inputs;

static void observe(const char *path, bool optional) {
    const int64_t stamp = dir_revision(path);
    if (optional && stamp == -SCENE_ENOENT) {
        return;
    }
    if (stamp <= 0 || inputs.count == MODULE_LIMIT + 1U) {
        fail("store directory", path);
    }
    const size_t i = inputs.count++;
    memcpy(inputs.observed[i].path, path, strlen(path) + 1U);
    inputs.observed[i].stamp = stamp;
}

void store_begin(void) {
    observe(STORE, false);
}

void store_validate(void) {
    for (size_t i = 0; i < inputs.count; ++i) {
        const char *path = inputs.observed[i].path;
        if (dir_revision(path) != inputs.observed[i].stamp) {
            fail("store changed", path);
        }
    }
}

/* Only complete packages and short references are published here. The
 * latter always point straight to a package, never to another reference. */
static struct history scan(const char *name, uint32_t version, bool list) {
    char path[128];
    location(path, name);
    if (inputs.count) {
        observe(path, true);
    }
    struct history h = {0};
    char leaf[SCENE_FILENAME_CAP];
    for (;;) {
        const int found = listdir_ex(path, h.count, leaf, sizeof(leaf));
        if (found == -SCENE_ENOENT && !h.count) {
            return h;
        }
        if (!found) {
            break;
        }
        if (found < 0 || h.count == HISTORY_LIMIT) {
            fail("store enumeration", name);
        }
        ++h.count;
    }
    /* Only previously published releases are valid selection targets. */
    struct content {
        uint32_t version, crc;
    };
    static struct content versions[HISTORY_LIMIT + 1];
    for (uint32_t i = 1; i <= h.count; ++i) {
        versions[i] = (struct content){0};
        record_path(path, name, i);
        const int fd = open(path, SCENE_O_STABLE);
        if (fd < 0) {
            fail("missing package record", path);
        }
        const int64_t bytes = lseek(fd, 0, SCENE_SEEK_END);
        if (lseek(fd, 0, SCENE_SEEK_SET)) {
            fail("record seek", path);
        }
        h.previous = h.selected;
        if (bytes == sizeof(struct selection)) {
            struct selection s;
            if (read(fd, &s, sizeof(s)) != sizeof(s) || memcmp(s.magic, "SCNSEL01", 8) ||
                s.target == 0 || s.target >= i || !s.version ||
                s.version != versions[s.target].version || s.content != versions[s.target].crc ||
                checksum(&s, sizeof(s), &s.checksum) != s.checksum) {
                fail("selection record", path);
            }
            h.selected = s.target;
        } else {
            struct package p;
            if (bytes < (int64_t)sizeof(p) || read(fd, &p, sizeof(p)) != sizeof(p) ||
                memcmp(p.magic, "SCNPKG01", 8) || !p.version || p.size != bytes ||
                p.name[sizeof(p.name) - 1] || strcmp(p.name, name)) {
                fail("package header", path);
            }
            if (list) {
                show(name, p.version);
            }
            versions[i] = (struct content){p.version, p.checksum};
            h.selected = i;
            if (p.version == version) {
                h.requested = i;
            }
        }
        close(fd);
    }
    return h;
}

struct history history(const char *name, uint32_t version) {
    return scan(name, version, false);
}

void list_versions(const char *name) {
    const int64_t revision = fs_revision();
    if (!scan(name, 0, true).count || revision < 0 || fs_revision() != revision) {
        fail("missing or changed store", name);
    }
}

struct package *selected(const char *name, uint32_t record) {
    char path[128];
    if (!record) {
        fail("release unavailable", name);
    }
    record_path(path, name, record);
    struct package *p = package_read(path);
    if (strcmp(p->name, name)) {
        fail("package identity", name);
    }
    return p;
}

void publish_record(const char *name, uint32_t number_, const void *data, size_t size,
        int64_t revision) {
    if (!number_ || number_ > HISTORY_LIMIT || revision < 0) {
        fail("store limit or disk error", name);
    }
    char path[128], temporary[] = "/data/00000000.PKG";
    record_path(path, name, number_);
    int fd = -SCENE_EEXIST;
    for (uint32_t i = 0; i < 256 && fd == -SCENE_EEXIST; ++i) {
        hex(temporary + 6, (uint32_t)getpid() * 256U + i);
        fd = fs_guarded(revision, SCENE_SYS_OPEN, temporary, SCENE_O_CREAT | SCENE_O_EXCL |
            SCENE_O_PRIVATE | SCENE_O_WRONLY | SCENE_O_TRACK_REVISION);
    }
    if (fd < 0) {
        fail("store changed or unavailable", name);
    }
    if (write_all(fd, data, size) || publish(fd, path)) {
        if (publish(fd, 0)) {
            fail("cannot discard staging file", temporary);
        }
        fail("publish transaction", name);
    }
}

void list_store(void) {
    const int64_t revision = fs_revision();
    char leaf[SCENE_FILENAME_CAP];
    for (size_t i = 0;; ++i) {
        const int found = listdir_ex(STORE, i, leaf, sizeof(leaf));
        if (!found || found == -SCENE_ENOENT) {
            break;
        }
        if (found < 0) {
            fail("store unavailable", STORE);
        }
        /* FAT short names can be reported in capitals. */
        for (size_t j = 0; leaf[j]; ++j) {
            if (leaf[j] >= 'A' && leaf[j] <= 'Z') {
                leaf[j] += 'a' - 'A';
            }
        }
        const struct history h = history(leaf, 0);
        if (h.selected) {
            struct package *p = selected(leaf, h.selected);
            print_record(p);
            package_release(p);
        }
    }
    if (revision < 0 || fs_revision() != revision) {
        fail("store changed", STORE);
    }
}
