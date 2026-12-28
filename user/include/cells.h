#ifndef SCENE_CELLS_H
#define SCENE_CELLS_H

#include <stddef.h>
#include <stdint.h>

int read_exact(int fd, void *data, size_t size);
int read_resource(const char *path, void *data, size_t size);
int cells_init(void);
unsigned cell_width(uint32_t scalar);

#endif
