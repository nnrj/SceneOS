#ifndef SCENE_CELLS_H
#define SCENE_CELLS_H

#include <stddef.h>
#include <stdint.h>

int read_exact(int fd, void *data, size_t size);
int read_resource(const char *path, void *data, size_t size);
#define EXTRA_GLYPHS 24576U
int cells_load(uint8_t (*rows)[32]);
static inline int cells_init(void) { return cells_load(0); }
int extra_glyph(uint32_t scalar);
unsigned cell_width(uint32_t scalar);

#define CLUSTER_LIMIT 23U
struct glyphs {
    uint32_t value[CLUSTER_LIMIT * 4U];
    uint8_t column[CLUSTER_LIMIT * 4U];
    size_t count;
};

unsigned shape_cluster(struct glyphs *g, const uint32_t *text, size_t length);
unsigned cluster_width(const uint32_t *text, size_t length);

#endif
