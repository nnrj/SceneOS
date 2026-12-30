#include <scene/image.h>

#define NEWC_HEADER 110U

_Static_assert(SCENE_INITRAMFS_FILES + SCENE_INITRAMFS_DIRS <= UINT16_MAX,
    "archive handles, file slots and sibling ordinals must fit in 16 bits");

static bool equal(const char *a, const char *b) {
    while (*a != 0 && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static bool hex(const uint8_t *p, uint32_t *value) {
    uint32_t result = 0;
    for (size_t i = 0; i < 8U; ++i) {
        const uint32_t digit = p[i];
        result <<= 4U;
        if (digit >= '0' && digit <= '9') {
            result |= digit - '0';
        } else if ((digit | 32U) >= 'a' && (digit | 32U) <= 'f') {
            result |= (digit | 32U) - 'a' + 10U;
        } else {
            return false;
        }
    }
    *value = result;
    return true;
}

static bool valid_name(const char *name, size_t length) {
    if (length < 2U || length > SCENE_NEWC_NAME_LIMIT || name[length - 1U] != 0) {
        return false;
    }
    size_t start = 0;
    for (size_t i = 0; i < length; ++i) {
        if (name[i] == '/' || i == length - 1U) {
            if (start == i || (name[start] == '.' && (i - start == 1U ||
                (i - start == 2U && name[start + 1U] == '.')))) {
                return false;
            }
            start = i + 1U;
        } else if (name[i] < ' ' || name[i] == '\\') {
            return false;
        }
    }
    return true;
}

static size_t component_length(const char *s) {
    size_t n = 0;
    while (s[n] && s[n] != '/') {
        ++n;
    }
    return n;
}

static const struct scene_archive_node *child(const struct scene_initramfs *fs,
        uint16_t parent, const char *name, size_t length, uint16_t *ordinal) {
    *ordinal = 0;
    for (size_t i = 0; i < fs->nodes; ++i) {
        const struct scene_archive_node *node = &fs->tree[i];
        if (node->parent != parent) {
            continue;
        }
        ++*ordinal;
        if (node->length == length) {
            size_t n = 0;
            while (n < length && name[n] == node->component[n]) {
                ++n;
            }
            if (n == length) {
                return node;
            }
        }
    }
    return 0;
}

/* newc need not order siblings together. Insert each directory once on
 * first encounter and reject file/directory collisions in either order. */
static bool index_path(struct scene_initramfs *fs, const char *name) {
    uint16_t parent = 0;
    for (;;) {
        const size_t length = component_length(name);
        const bool leaf = !name[length];
        uint16_t ordinal;
        const struct scene_archive_node *node = child(fs, parent, name, length, &ordinal);
        if (node) {
            if (leaf || node->slot) {
                return false;
            }
        } else {
            if ((!leaf && fs->nodes - fs->count >= SCENE_INITRAMFS_DIRS) ||
                fs->nodes == SCENE_INITRAMFS_DIRS + SCENE_INITRAMFS_FILES) {
                return false;
            }
            fs->tree[fs->nodes] = (struct scene_archive_node){
                name, (uint16_t)length, parent, ordinal, (uint16_t)(leaf ? fs->count + 1U : 0U)
            };
            node = &fs->tree[fs->nodes++];
        }
        if (leaf) {
            return true;
        }
        parent = (uint16_t)(node - fs->tree + 1);
        name += length + 1U;
    }
}

static bool index_files(struct scene_initramfs *fs, const uint8_t *bytes, size_t size) {
    size_t pos = 0;
    while (size - pos >= NEWC_HEADER) {
        const uint8_t *header = bytes + pos;
        for (size_t i = 0; i < 6U; ++i) {
            if (header[i] != (uint8_t)"070701"[i]) {
                return false;
            }
        }
        uint32_t fields[13];
        for (size_t i = 0; i < 13U; ++i) {
            if (!hex(header + 6U + 8U * i, &fields[i])) {
                return false;
            }
        }
        const size_t length = fields[11];
        const size_t payload = fields[6];
        pos += NEWC_HEADER;
        const char *name = (const char *)(bytes + pos);
        if (length > size - pos || !valid_name(name, length)) {
            return false;
        }
        pos = (pos + length + 3U) & ~(size_t)3U;
        if (pos > size || payload > size - pos || fields[12] != 0) {
            return false;
        }
        if (equal(name, "TRAILER!!!")) {
            while (pos < size && bytes[pos] == 0) {
                ++pos;
            }
            return payload == 0 && pos == size;
        }
        if ((fields[1] & 0170000U) != 0100000U || fields[4] != 1U ||
            fs->count == SCENE_INITRAMFS_FILES) {
            return false;
        }
        if (!index_path(fs, name)) {
            return false;
        }
        fs->files[fs->count].executable = (fields[1] & 0111U) != 0;
        fs->files[fs->count].image = (struct scene_file_image){bytes + pos, payload};
        ++fs->count;
        pos = (pos + payload + 3U) & ~(size_t)3U;
        if (pos > size) {
            return false;
        }
    }
    return false;
}

bool scene_initramfs_mount(struct scene_initramfs *fs, const uint8_t *bytes, size_t size) {
    if (fs == 0) {
        return false;
    }
    fs->count = fs->nodes = 0;
    if (bytes == 0 || size > UINT32_MAX || !index_files(fs, bytes, size)) {
        fs->count = fs->nodes = 0;
        return false;
    }
    return true;
}

const struct scene_archive_node *scene_initramfs_lookup(const struct scene_initramfs *fs,
        const char *path) {
    if (!fs || !path || *path != '/') {
        return 0;
    }
    uint16_t parent = 0;
    while (*path == '/') {
        ++path;
        const size_t length = component_length(path);
        uint16_t ordinal;
        const struct scene_archive_node *node = child(fs, parent, path, length, &ordinal);
        if (!node || !path[length]) {
            return node;
        }
        parent = (uint16_t)(node - fs->tree + 1);
        path += length;
    }
    return 0;
}

bool scene_initramfs_child(const struct scene_initramfs *fs, const char *path,
        size_t index, char name[SCENE_PATH_MAX]) {
    const struct scene_archive_node *dir = scene_initramfs_lookup(fs, path);
    if (!dir || dir->slot) {
        return false;
    }
    const uint16_t parent = (uint16_t)(dir - fs->tree + 1);
    for (size_t i = 0; i < fs->nodes; ++i) {
        const struct scene_archive_node *node = &fs->tree[i];
        if (node->parent == parent && node->ordinal == index) {
            for (size_t j = 0; j < node->length; ++j) {
                name[j] = node->component[j];
            }
            name[node->length] = 0;
            return true;
        }
    }
    return false;
}

const struct scene_file_image *scene_initramfs_open(
    const struct scene_initramfs *fs, const char *path, bool executable
) {
    const struct scene_archive_node *node = scene_initramfs_lookup(fs, path);
    if (!node || !node->slot || (executable && !fs->files[node->slot - 1U].executable)) {
        return 0;
    }
    return &fs->files[node->slot - 1U].image;
}
