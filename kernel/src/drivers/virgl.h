#ifndef SCENE_VIRGL_H
#define SCENE_VIRGL_H

#include <stdbool.h>
#include <stdint.h>
#include <scene/abi.h>

/* Private resource namespace, independent of context-local object handles. */
#define VIRGL_TARGET 1U
#define VIRGL_SOURCE 2U
#define VIRGL_VERTICES 3U
#define VIRGL_DEPTH 4U
#define VIRGL_Z16 16U
#define VIRGL_RGBA8 67U
#define VIRGL_FLOAT4 31U
#define VIRGL_TRIANGLE_BYTES 48U
#define VIRGL_QUAD_BYTES (6U * 32U)
#define VIRGL_VERTEX_BYTES (VIRGL_TRIANGLE_BYTES + VIRGL_QUAD_BYTES)
#define VIRGL_WORDS 384U

struct virgl_stream {
    uint32_t size, padding, words[VIRGL_WORDS];
};

void virgl_pipeline(struct virgl_stream *stream, uint32_t width, uint32_t height);
void virgl_depth_setup(struct virgl_stream *stream, uint32_t width, uint32_t height);
void virgl_project(struct virgl_stream *stream, const struct scene_plane *plane, bool first);
void virgl_draw(struct virgl_stream *stream, uint32_t width, uint32_t height,
    uint32_t source_width, uint32_t source_height,
    uint32_t x, uint32_t y, uint32_t right, uint32_t bottom, bool blend);

#endif
