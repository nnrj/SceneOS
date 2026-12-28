#include <cells.h>
#include <scene.h>

static uint8_t wide[65536U / 8U];

int read_exact(int fd, void *data, size_t size) {
    uint8_t *dest = data;
    size_t pos = 0;
    while (pos < size) {
        const int64_t count = read(fd, dest + pos, size - pos);
        if (count <= 0 || (uint64_t)count > size - pos) {
            break;
        }
        pos += (size_t)count;
    }
    return pos == size;
}

int read_resource(const char *path, void *data, size_t size) {
    const int fd = open(path, SCENE_O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    uint8_t byte;
    const int ok = read_exact(fd, data, size) && read(fd, &byte, 1U) == 0;
    return close(fd) == 0 && ok;
}

int cells_init(void) {
    return read_resource("/share/width.bin", wide, sizeof(wide));
}

unsigned cell_width(uint32_t scalar) {
    if (scalar > 0xffffU || scalar < 128U) {
        return 1U;
    }
    return 1U + ((wide[scalar / 8U] >> (scalar % 8U)) & 1U);
}
