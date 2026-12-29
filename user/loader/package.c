#include "package.h"

static bool token(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

bool library_identity(const char *s) {
    size_t n = 0;
    while (token(s[n]) || (s[n] >= 'A' && s[n] <= 'Z')) {
        ++n;
    }
    if (!n || s[n++] != '@' || s[n] < '1' || s[n] > '9') {
        return false;
    }
    while (s[n] >= '0' && s[n] <= '9') {
        ++n;
    }
    return !s[n] && n < NAME_LIMIT;
}

/* Restrict disk store identities to a single spelling under FAT folding. */
bool package_name(const char *s, bool library) {
    if (strlen(s) >= 32) {
        return false;
    }
    if (library) {
        if (!library_identity(s)) {
            return false;
        }
    } else if (s[0] < 'a' || s[0] > 'z') {
        return false;
    }
    for (; *s; ++s) {
        if (!token(*s) && (!library || *s != '@')) {
            return false;
        }
    }
    return true;
}

uint32_t checksum(void *data, size_t bytes, uint32_t *field) {
    const uint32_t saved = *field; /* Field is zero for calculation and restored on return. */
    *field = 0;
    const uint8_t *p = data;
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < bytes; ++i) {
        crc ^= p[i];
        for (int j = 0; j < 8; ++j) {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0);
        }
    }
    *field = saved;
    return ~crc;
}

static bool padded(const char *s, size_t limit) {
    size_t i = 0;
    while (i < limit && s[i]) {
        ++i;
    }
    if (!i || i == limit) {
        return false;
    }
    while (i < limit) {
        if (s[i++]) {
            return false;
        }
    }
    return true;
}

const struct item *find_item(const struct package *p, uint32_t role, const char *name) {
    for (size_t i = 0; i < p->count; ++i) {
        const struct item *e = &p->items[i];
        if (e->role == role && !strcmp(e->name, name)) {
            return e;
        }
    }
    return 0;
}

static bool validate(struct package *p, size_t bytes) {
    if (bytes < sizeof(*p) || memcmp(p->magic, "SCNPKG01", 8) || p->size != bytes ||
        !p->version || !p->count || p->count > PACKAGE_ITEMS || p->reserved ||
        p->library > 1 || (p->library && p->count != 1) ||
        !padded(p->name, sizeof(p->name)) || !package_name(p->name, p->library != 0) ||
        checksum(p, bytes, &p->checksum) != p->checksum) {
        return false;
    }
    size_t next = sizeof(*p) + p->count * sizeof(struct item);
    if (next > bytes) {
        return false;
    }
    for (size_t i = 0; i < p->count; ++i) {
        const struct item *e = &p->items[i];
        if (!padded(e->name, sizeof(e->name)) || e->offset != next || e->size > bytes - next) {
            return false;
        }
        if (i == 0) {
            if (e->role != (p->library ? SHARED : PROGRAM) || strcmp(e->name, p->name)) {
                return false;
            }
        } else {
            if (!library_identity(e->name) ||
                (e->role != PRIVATE && e->role != STORE_LIB && e->role != BIND)) {
                return false;
            }
            for (size_t j = 1; j < i; ++j) {
                if (p->items[j].role == e->role && !strcmp(e->name, p->items[j].name)) {
                    return false;
                }
            }
        }
        if (e->role == BIND) {
            if (e->size || e->source < LIB || e->source > SYSTEM) {
                return false;
            }
        } else if (e->size < 64 || e->source) {
            return false;
        }
        next += e->size;
    }
    return next == bytes;
}

struct package *package_read(const char *path) {
    const int fd = open(path, SCENE_O_STABLE);
    if (fd < 0) {
        fail("package unavailable", path);
    }
    const int64_t bytes = lseek(fd, 0, SCENE_SEEK_END);
    if (bytes <= 0 || bytes > PACKAGE_LIMIT || lseek(fd, 0, SCENE_SEEK_SET)) {
        fail("package size", path);
    }
    struct package *p = scene_map((size_t)bytes);
    if (!p) {
        fail("package memory", path);
    }
    int64_t used = 0;
    while (used < bytes) {
        const int64_t n = read(fd, (uint8_t *)p + used, (size_t)(bytes - used));
        if (n <= 0) {
            fail("package read", path);
        }
        used += n;
    }
    close(fd);
    if (!validate(p, (size_t)bytes)) {
        fail("package format or checksum", path);
    }
    return p;
}

void package_release(struct package *p) {
    if (scene_unmap(p)) {
        fail("package release", STORE);
    }
}
