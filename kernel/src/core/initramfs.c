#include <scene/image.h>

#define NEWC_HEADER 110U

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
    if (length < 2U || length >= SCENE_PATH_MAX || name[length - 1U] != 0) {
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
        for (size_t i = 0; i < fs->count; ++i) {
            if (equal(fs->files[i].name, name)) {
                return false;
            }
        }
        fs->files[fs->count].name = name;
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
    fs->count = 0;
    if (bytes == 0 || size > UINT32_MAX || !index_files(fs, bytes, size)) {
        fs->count = 0;
        return false;
    }
    return true;
}

const struct scene_file_image *scene_initramfs_open(
    const struct scene_initramfs *fs, const char *path, bool executable
) {
    if (fs == 0 || path == 0 || *path != '/') {
        return 0;
    }
    for (size_t i = 0; i < fs->count; ++i) {
        if ((!executable || fs->files[i].executable) && equal(path + 1, fs->files[i].name)) {
            return &fs->files[i].image;
        }
    }
    return 0;
}
