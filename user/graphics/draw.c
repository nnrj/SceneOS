#include <draw.h>
#include <font.h>
#include <window.h>
#include <cells.h>
#include <unicode.h>
#include <scene/utf8.h>

/* Read-only font data in the boot archive. Each BMP code point occupies a
 * fixed 32-byte slot with one or two bytes per scanline, MSB first. */
static uint8_t plane[65536][32];
static uint8_t extra[EXTRA_GLYPHS][32];

int font_init(void) {
    return cells_load(extra) && read_resource("/share/plane.bin", plane, sizeof(plane));
}

static uint32_t mix(uint32_t dst, uint32_t src, uint32_t a) {
    const uint32_t rb = ((src & 0xff00ffU) * a + (dst & 0xff00ffU) * (256U - a)) >> 8U;
    const uint32_t g = ((src & 0xff00U) * a + (dst & 0xff00U) * (256U - a)) >> 8U;
    return 0xff000000U | (rb & 0xff00ffU) | (g & 0xff00U);
}

/* Preserve straight alpha while building a transparent desktop layer.
 * Existing opaque canvases keep their original integer color mapping. */
static uint32_t over(uint32_t dst, uint32_t src, uint32_t a) {
    const uint32_t b = dst >> 24U;
    if (b == 255U) {
        return mix(dst, src, a);
    }
    if (!b || !a) {
        return a ? src : dst;
    }
    const uint32_t foreground = a * 255U, background = b * (255U - a);
    const uint32_t sum = foreground + background;
    uint32_t result = ((sum + 127U) / 255U) << 24U;
    for (unsigned bits = 0; bits < 24; bits += 8) {
        const uint32_t channel = ((src >> bits) & 255U) * foreground +
            ((dst >> bits) & 255U) * background;
        result |= ((channel + sum / 2U) / sum) << bits;
    }
    return result;
}

static void fill_pixels(struct surface s, int x, int y, int w, int h, uint32_t color) {
    const int x2 = x + w > s.width ? s.width : x + w;
    const int y2 = y + h > s.height ? s.height : y + h;
    const uint32_t alpha = color >> 24U;
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    for (int j = y; j < y2; ++j) {
        for (int i = x; i < x2; ++i) {
            uint32_t *pixel = &s.pixels[j * s.width + i];
            *pixel = alpha == 255U ? color : over(*pixel, color, alpha);
        }
    }
}

void box(struct surface s, int x, int y, int w, int h, uint32_t color) {
    if (s.scale == 100) {
        fill_pixels(s, s.ox + x, s.oy + y, w, h, color);
        return;
    }
    const int left = pixel_x(s, x), top = pixel_y(s, y);
    fill_pixels(native_surface(s), left, top, pixel_x(s, x + w) - left, pixel_y(s, y + h) - top, color);
}

void round_box(struct surface s, int x, int y, int w, int h, int radius, uint32_t color) {
    w = pixel_x(s, x + w) - pixel_x(s, x);
    h = pixel_y(s, y + h) - pixel_y(s, y);
    x = pixel_x(s, x);
    y = pixel_y(s, y);
    radius = scaled(radius, s.scale);
    s = native_surface(s);
    for (int i = 0; i < h; ++i) {
        const int edge = i < h - 1 - i ? i : h - 1 - i;
        int cut = 0;
        if (edge < radius) {
            const int d = radius - edge - 1;
            while ((radius - cut) * (radius - cut) + d * d > radius * radius) {
                ++cut;
            }
        }
        fill_pixels(s, x + cut, y + i, w - 2 * cut, 1, color);
    }
}

static void bitmap(struct surface s, int x, int y, uint32_t scalar, int lines, uint32_t color) {
    const int cells = (int)cell_width(scalar);
    const int width = cells * lines / 2;
    const int left = x + (cells * (int)FONT_ADVANCE(lines) - width) / 2;
    const int stroke = lines >= 16 ? lines / 16 : 1;
    static const uint8_t empty[32] = {0};
    const int slot = scalar > 0xffffU ? extra_glyph(scalar) : -1;
    const uint8_t *rows = scalar <= 0xffffU ? plane[scalar] : slot >= 0 ? extra[slot] : empty;
    int ink = 0;
    for (int row = 0; row < 16; ++row) {
        for (int bit = 0; bit < cells * 8; ++bit) {
            if (rows[row * cells + bit / 8] & (0x80U >> (bit % 8))) {
                const int x0 = bit * lines / 16, y0 = row * lines / 16;
                const int w = (bit + 1) * lines / 16 - x0;
                const int h = (row + 1) * lines / 16 - y0;
                box(s, left + x0, y + y0, w ? w : 1, h ? h : 1, color);
                ink = 1;
            }
        }
    }
    if (!ink && scalar != 0x3000U && scalar != 0xa0U && scalar != 0x200bU) {
        box(s, left, y, width, stroke, color);
        box(s, left, y + lines - stroke, width, stroke, color);
        box(s, left, y, stroke, lines, color);
        box(s, left + width - stroke, y, stroke, lines, color);
    }
}

static void glyph_at(struct surface s, int x, int y, uint32_t scalar, int lines, uint32_t color) {
    if (scalar <= 32 || scalar == 0xa0 || scalar == 0x3000 || scalar == 0x200b) {
        return;
    }
    const int advance = (int)FONT_ADVANCE(lines) * (int)cell_width(scalar);
    if (pixel_x(s, x) >= s.stride || pixel_y(s, y) >= s.rows ||
            pixel_x(s, x + advance) <= 0 || pixel_y(s, y + lines) <= 0) {
        return;
    }
    const int width = scaled(x + advance, s.scale) - scaled(x, s.scale);
    const int height = scaled(y + lines, s.scale) - scaled(y, s.scale);
    const uint8_t *mask = outline_mask(scalar, width, height);
    if (!mask) {
        bitmap(s, x, y, scalar, lines, color);
        return;
    }
    x = pixel_x(s, x);
    y = pixel_y(s, y);
    s = native_surface(s);
    const uint32_t opacity = color >> 24;
    for (int j = y < 0 ? -y : 0; j < height && y + j < s.height; ++j) {
        for (int i = x < 0 ? -x : 0; i < width && x + i < s.width; ++i) {
            const uint32_t a = (opacity * mask[j * width + i] + 127) / 255;
            if (a) {
                uint32_t *pixel = &s.pixels[(y + j) * s.width + x + i];
                const uint32_t src = (color & 0xffffffU) | (a << 24);
                *pixel = a == 255 ? src : over(*pixel, src, a);
            }
        }
    }
}

/* Scale one 8-pixel Arabic outline to the exact width of its logical
 * cells. The baseline reaches both edges, including at packet breaks.
 * A lam-alef occupies two independently editable cell positions. */
int positioned_glyph(struct surface s, const struct window_packet *p) {
    const int sized = p->operation == WINDOW_GLYPH_SIZE;
    const unsigned lines = sized ? p->height >> 8 : FONT_DEFAULT;
    const unsigned joins = sized ? p->height & 255U : p->height;
    if (!font_valid(lines) || p->width < 1 || p->width > 2 || joins > 3 ||
            !p->key || p->key > CLUSTER_LIMIT ||
            p->x >= (uint32_t)s.width || p->y >= (uint32_t)s.height) {
        return 0;
    }
    uint32_t values[CLUSTER_LIMIT];
    memcpy(values, p->text, p->key * sizeof(*values));
    const uint32_t glyph = values[0];
    if (glyph > 0xffff || (glyph && cell_width(glyph) != 1) ||
            (p->width == 2 && (glyph < 0xfef5 || glyph > 0xfefc)) ||
            (p->width == 1 && glyph && glyph != 0x640 &&
             !(glyph >= 0xfe80 && glyph < 0xfef5) && !(glyph >= 0xfb50 && glyph <= 0xfbff) &&
             !(glyph >= 0x600 && glyph < 0x700))) {
        return 0;
    }
    for (unsigned i = 1; i < p->key; ++i) {
        const uint32_t c = values[i];
        if (c != 0x200c && c != 0x200d && (c > 0x10ffff || !nonspacing_mark(c) || cell_width(c) != 1)) {
            return 0;
        }
    }
    const int x = (int)p->x, y = (int)p->y;
    if (glyph) {
        const int width = (int)(FONT_ADVANCE(lines) * p->width);
        for (int row = 0; row < 16; ++row) {
            uint8_t bits = plane[glyph][row];
            if (row == 10) {
                if (joins & 1U) {
                    bits |= 1;
                }
                if (joins & 2U) {
                    bits |= 128;
                }
            }
            for (int col = 0; col < 8; ++col) {
                if (bits & (128U >> col)) {
                    const int left = col * width / 8;
                    const int top = row * (int)lines / 16;
                    const int h = (row + 1) * (int)lines / 16 - top;
                    box(s, x + left, y + top, (col + 1) * width / 8 - left, h ? h : 1, p->color);
                }
            }
        }
    }
    for (unsigned i = 1; i < p->key; ++i) {
        if (values[i] != 0x200c && values[i] != 0x200d) {
            glyph_at(s, x, y, values[i], (int)lines, p->color);
        }
    }
    return (int)lines;
}

static int draw_cluster(struct surface s, int x, int y, const uint32_t *text, size_t n,
        int lines, uint32_t color) {
    const int advance = (int)FONT_ADVANCE(lines);
    struct glyphs run;
    const unsigned cells = shape_cluster(&run, text, n);
    for (size_t i = 0; i < run.count; ++i) {
        glyph_at(s, x + advance * run.column[i], y, run.value[i], lines, color);
    }
    return advance * (int)cells;
}

void label(struct surface s, int x, int y, const char *text, int scale, uint32_t color) {
    sized_label(s, x, y, text, scale * 8, color);
}

void sized_label(struct surface s, int x, int y, const char *text, int lines, uint32_t color) {
    struct scene_utf8_stream stream = {0};
    struct grapheme state = {0};
    uint32_t cluster[CLUSTER_LIMIT], scalars[2];
    size_t n = 0;
    for (;;) {
        const uint8_t byte = (uint8_t)*text++;
        const size_t count = byte ? scene_utf8_feed(&stream, byte, scalars) :
            scene_utf8_finish(&stream, scalars);
        for (size_t i = 0; i < count; ++i) {
            if (grapheme_step(&state, scalars[i]) && n) {
                x += draw_cluster(s, x, y, cluster, n, lines, color);
                n = 0;
            }
            if (n < CLUSTER_LIMIT) {
                cluster[n] = scalars[i];
            }
            ++n;
        }
        if (!byte) {
            break;
        }
    }
    if (n) {
        (void)draw_cluster(s, x, y, cluster, n, lines, color);
    }
}

static int ridge(int x, int width, const int *points) {
    const int scaled = x * 16;
    const int i = scaled / width;
    return points[i] + (points[i + 1] - points[i]) * (scaled % width) / width;
}

void wallpaper(struct surface s) {
    static const int far[] = {265,235,267,252,278,324,301,339,279,248,274,215,245,215,259,198,213};
    static const int mid[] = {342,365,402,410,397,368,393,400,379,421,415,372,355,386,310,283,275};
    static const int near[] = {420,440,470,522,495,530,570,565,606,598,577,539,535,502,481,468,445};
    const int horizon = s.height * 3 / 5;
    const int sun = s.width * 4 / 5;
    const int cy = s.height / 5;
    const int r = s.height / 12;
    for (int y = 0; y < s.height; ++y) {
        const uint32_t sky = y < horizon ?
            mix(style(0xff24769c, 0xff101b38), style(0xfff6dba9, 0xff65578a), (uint32_t)(y * 256 / horizon)) :
            mix(style(0xff81c0bd, 0xff285272), style(0xff176a80, 0xff101c34), (uint32_t)((y - horizon) * 256 / (s.height - horizon)));
        box(s, 0, y, s.width, 1, sky);
    }
    for (int x = 0; x < s.width; ++x) {
        const int dx = x - sun;
        if (dx >= -r && dx <= r) {
            int dy = 0;
            while ((dy + 1) * (dy + 1) + dx * dx <= r * r) {
                ++dy;
            }
            box(s, x, cy - dy, 1, 2 * dy + 1, style(0xffffe6ad, 0xffe3e6fc));
        }
        const int a = ridge(x, s.width, far) * s.height / 768;
        const int b = ridge(x, s.width, mid) * s.height / 768;
        const int c = ridge(x, s.width, near) * s.height / 768;
        box(s, x, a, 1, horizon - a, style(0xff628d9e, 0xff3c4872));
        box(s, x, b, 1, horizon - b, style(0xff376881, 0xff232f51));
        box(s, x, c, 1, s.height - c, style(0xff164e61, 0xff111d37));
        const int edge = s.height * 4 / 5 + (x - s.width / 2) * s.height / (s.width * 5);
        box(s, x, edge, 1, s.height - edge, style(0xff10354a, 0xff09142a));
    }
    for (int i = 0; i < 70; ++i) {
        const int x = (i * 307 + 71) % s.width;
        const int y = horizon + (i * 47) % (s.height / 9);
        if (y < ridge(x, s.width, near) * s.height / 768) {
            box(s, x, y, 16 + (i * 11) % 62, 1, 0x629fe6da);
        }
    }
}

void pointer(struct surface s, int x, int y) {
    static const char cursor[][17] = {
        "X", "XX", "XOX", "XOOX", "XOOOX", "XOOOOX", "XOOOOOX",
        "XOOOOOOX", "XOOOOOOOX", "XOOOOOOOOX", "XOOOOOOOOOX", "XOOOOOOOOOOX",
        "XOOOOOOOOOOOX", "XOOOOOOXXXXXXX", "XOOOXOOX", "XOOX XOOX", "XOX  XOOX",
        "XX    XOOX", "X     XOOX", "       XOOX", "       XOOX", "        XX"
    };
    for (unsigned row = 0; row < sizeof(cursor) / sizeof(cursor[0]); ++row) {
        for (int col = 0; cursor[row][col] != 0; ++col) {
            if (cursor[row][col] != ' ') {
                box(s, x + col, y + (int)row, 1, 1,
                    cursor[row][col] == 'O' ? 0xffffffff : 0xff091520);
            }
        }
    }
}
