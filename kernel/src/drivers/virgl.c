#include "virgl.h"
#include <scene/memory.h>

/* Gallium command header: opcode, object type and number of following
 * DWORDs. Only these fixed programs reach the renderer. No user code,
 * resource handles, or user-supplied command lengths are interpreted. */
#define CMD(op, n) ((op) | ((n) << 16))
#define CREATE(type, n) CMD(1U | ((type) << 8), n)
#define BIND(type) CMD(2U | ((type) << 8), 1U)
#define ONE 0x3f800000U
#define NEG_ONE 0xbf800000U
#define THREE 0x40400000U
#define HALF 0x3f000000U
#define WORDS(s) ((sizeof(s) + 3U) / 4U)

enum {
    BLEND = 1, RASTERIZER, DEPTH_STENCIL, SHADER, ELEMENTS, VIEW, SAMPLER, SURFACE
};
enum {
    OPAQUE = 1, CLIPPED, NO_DEPTH, POSITION, COLOR, TEXELS, NEAREST, VERTEX, FRAGMENT, OVER
};
/* Gallium blend factors for straight-alpha source over opaque color. */
#define SRC_ALPHA 3U
#define INV_SRC_ALPHA 19U
#define BLEND_ONE 1U
#define SRC_OVER (1U | (SRC_ALPHA << 4) | (INV_SRC_ALPHA << 9) | \
                  (BLEND_ONE << 17) | (INV_SRC_ALPHA << 22) | (15U << 27))
enum {
    VIEWPORT = 4, FRAMEBUFFER = 5, VERTEX_BUFFERS = 6, DRAW_VBO = 8,
    INLINE_WRITE = 9, SAMPLER_VIEWS = 10, CONSTANT_BUFFER = 12,
    SCISSOR = 15, BIND_SAMPLERS = 18, BIND_SHADER = 31
};

static const char vertex[] =
    "VERT\n"
    "DCL IN[0]\n"
    "DCL OUT[0], POSITION\n"
    "MOV OUT[0], IN[0]\n"
    "END\n";

/* Match the desktop hit test exactly. Float interpolation with a nearest
 * sampler would round half-pixel boundaries differently at fractional DPI. */
static const char fragment[] =
    "FRAG\n"
    "DCL IN[0], POSITION, LINEAR\n"
    "DCL OUT[0], COLOR\n"
    "DCL SAMP[0]\n"
    "DCL SVIEW[0], 2D, FLOAT\n"
    "DCL CONST[0]\n"
    "DCL TEMP[0]\n"
    "IMM[0] UINT32 {0, 0, 0, 0}\n"
    "F2U TEMP[0].xy, IN[0]\n"
    "UMUL TEMP[0].xy, TEMP[0], CONST[0]\n"
    "UDIV TEMP[0].xy, TEMP[0], CONST[0].zwzw\n"
    "MOV TEMP[0].zw, IMM[0]\n"
    "TXF OUT[0], TEMP[0], SAMP[0], 2D\n"
    "END\n";

/* Exactly representable half extent for a small nonzero integer. Avoid
 * floating-point instructions in the kernel, including during preemption. */
static uint32_t half_extent(uint32_t n) {
    const unsigned high = 31U - (unsigned)__builtin_clz(n);
    return ((126U + high) << 23) | ((n << (23U - high)) & 0x7fffffU);
}

void virgl_pipeline(struct virgl_stream *stream, uint32_t width, uint32_t height) {
    const uint32_t w = half_extent(width), h = half_extent(height);
    const uint32_t state[] = {
        CREATE(SURFACE, 5), COLOR, VIRGL_TARGET, VIRGL_RGBA8, 0, 0,
        CMD(FRAMEBUFFER, 3), 1, 0, COLOR,
        CMD(VIEWPORT, 7), 0, w, h, HALF, w, h, HALF,
        CREATE(BLEND, 11), OPAQUE, 0, 0, 15U << 27, 0, 0, 0, 0, 0, 0, 0,
        CREATE(BLEND, 11), OVER, 0, 0, SRC_OVER, 0, 0, 0, 0, 0, 0, 0,
        BIND(BLEND), OPAQUE,
        CREATE(DEPTH_STENCIL, 5), NO_DEPTH, 0, 0, 0, 0,
        BIND(DEPTH_STENCIL), NO_DEPTH,
        CREATE(RASTERIZER, 9), CLIPPED, 2U | (1U << 14) | (1U << 29), ONE, 0, 0, ONE, 0, 0, 0,
        BIND(RASTERIZER), CLIPPED,
        /* An oversized triangle covers the entire viewport without a diagonal seam. */
        CMD(INLINE_WRITE, 23), VIRGL_VERTICES, 0, 2, 0, 0, 0, 0, 0, VIRGL_VERTEX_BYTES, 1, 1,
        NEG_ONE, NEG_ONE, 0, ONE, THREE, NEG_ONE, 0, ONE, NEG_ONE, THREE, 0, ONE,
        CREATE(ELEMENTS, 5), POSITION, 0, 0, 0, VIRGL_FLOAT4,
        BIND(ELEMENTS), POSITION,
        CMD(VERTEX_BUFFERS, 3), 16, 0, VIRGL_VERTICES,
        CREATE(VIEW, 6), TEXELS, VIRGL_SOURCE, VIRGL_RGBA8, 0, 0, 0x688,
        CMD(SAMPLER_VIEWS, 3), 1, 0, TEXELS,
        CREATE(SAMPLER, 9), NEAREST, (2U << 11) | 0x92, 0, 0, 0, 0, 0, 0, 0,
        CMD(BIND_SAMPLERS, 3), 1, 0, NEAREST
    };
    /* Each shader has five metadata words, padded TGSI text including
     * the terminator, then a two-word bind. 128 is the token capacity. */
    const uint32_t vs[] = {CREATE(SHADER, 5 + WORDS(vertex)), VERTEX, 0, sizeof(vertex), 128, 0};
    const uint32_t fs[] = {CREATE(SHADER, 5 + WORDS(fragment)), FRAGMENT, 1, sizeof(fragment), 128, 0};
    const uint32_t bind[] = {CMD(BIND_SHADER, 2), VERTEX, 0, CMD(BIND_SHADER, 2), FRAGMENT, 1};
    enum { VS = sizeof(state), VT = VS + sizeof(vs), FS = VT + WORDS(vertex) * 4,
           FT = FS + sizeof(fs), BINDINGS = FT + WORDS(fragment) * 4, END = BINDINGS + sizeof(bind) };
    _Static_assert(END <= sizeof(stream->words), "VirGL initialization size");
    uint8_t *bytes = (uint8_t *)stream->words;
    stream->size = END;
    memset(bytes, 0, END);
    memcpy(bytes, state, sizeof(state));
    memcpy(bytes + VS, vs, sizeof(vs));
    memcpy(bytes + VT, vertex, sizeof(vertex));
    memcpy(bytes + FS, fs, sizeof(fs));
    memcpy(bytes + FT, fragment, sizeof(fragment));
    memcpy(bytes + BINDINGS, bind, sizeof(bind));
}

void virgl_draw(struct virgl_stream *stream, uint32_t width, uint32_t height,
        uint32_t source_width, uint32_t source_height,
        uint32_t x, uint32_t y, uint32_t right, uint32_t bottom, bool blend) {
    const uint32_t draw[] = {
        BIND(BLEND), blend ? OVER : OPAQUE,
        CMD(CONSTANT_BUFFER, 6), 1, 0, source_width, source_height, width, height,
        CMD(SCISSOR, 3), 0, x | (y << 16), right | (bottom << 16),
        CMD(DRAW_VBO, 12), 0, 3, 4, 0, 1, 0, 0, 0, 0, 0, 2, 0
    };
    _Static_assert(sizeof(draw) <= sizeof(stream->words), "VirGL draw size");
    stream->size = sizeof(draw);
    memcpy(stream->words, draw, sizeof(draw));
}
