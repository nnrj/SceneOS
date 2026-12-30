#include <draw.h>
#include <window.h>
#include <cells.h>
#include <unicode.h>
#include <scene/keymap.h>
#include <scene/utf8.h>

/* Read-only font data in the boot archive. Each BMP code point occupies a
 * fixed 32-byte slot with one or two bytes per scanline, MSB first. */
static uint8_t plane[65536][32];
static uint8_t extra[EXTRA_GLYPHS][32];

int font_init(void) {
    return cells_load(extra) && read_resource("/share/plane.bin", plane, sizeof(plane));
}

/* Five columns, seven rows, MSB at the left. Lowercase has a five-row body. */
static const uint8_t glyphs[128][7] = {
    ['!']={4,4,4,4,4,0,4}, ['"']={10,10,10}, ['#']={10,10,31,10,31,10,10},
    ['$']={4,15,20,14,5,30,4}, ['%']={25,25,2,4,8,19,19}, ['&']={12,18,20,8,21,18,13},
    ['\'']={4,4,8}, ['(']={2,4,8,8,8,4,2}, [')']={8,4,2,2,2,4,8},
    ['*']={0,4,21,14,21,4}, ['+']={0,4,4,31,4,4}, [',']={0,0,0,0,0,4,8},
    ['-']={0,0,0,31}, ['.']={0,0,0,0,0,0,4}, ['/']={1,1,2,4,8,16,16},
    ['0']={14,17,19,21,25,17,14}, ['1']={4,12,4,4,4,4,14},
    ['2']={14,17,1,2,4,8,31}, ['3']={30,1,1,14,1,1,30},
    ['4']={2,6,10,18,31,2,2}, ['5']={31,16,16,30,1,1,30},
    ['6']={6,8,16,30,17,17,14}, ['7']={31,1,2,4,8,8,8},
    ['8']={14,17,17,14,17,17,14}, ['9']={14,17,17,15,1,2,12},
    [':']={0,0,4,0,0,4}, [';']={0,0,4,0,0,4,8}, ['<']={1,2,4,8,4,2,1},
    ['=']={0,0,31,0,31}, ['>']={16,8,4,2,4,8,16}, ['?']={14,17,1,2,4,0,4},
    ['@']={14,17,23,21,23,16,14},
    ['A']={14,17,17,31,17,17,17}, ['B']={30,17,17,30,17,17,30},
    ['C']={14,17,16,16,16,17,14}, ['D']={30,17,17,17,17,17,30},
    ['E']={31,16,16,30,16,16,31}, ['F']={31,16,16,30,16,16,16},
    ['G']={14,17,16,23,17,17,14}, ['H']={17,17,17,31,17,17,17},
    ['I']={14,4,4,4,4,4,14}, ['J']={7,2,2,2,2,18,12},
    ['K']={17,18,20,24,20,18,17}, ['L']={16,16,16,16,16,16,31},
    ['M']={17,27,21,21,17,17,17}, ['N']={17,25,25,21,19,19,17},
    ['O']={14,17,17,17,17,17,14}, ['P']={30,17,17,30,16,16,16},
    ['Q']={14,17,17,17,21,18,13}, ['R']={30,17,17,30,20,18,17},
    ['S']={15,16,16,14,1,1,30}, ['T']={31,4,4,4,4,4,4},
    ['U']={17,17,17,17,17,17,14}, ['V']={17,17,17,17,17,10,4},
    ['W']={17,17,17,21,21,21,10}, ['X']={17,17,10,4,10,17,17},
    ['Y']={17,17,10,4,4,4,4}, ['Z']={31,1,2,4,8,16,31},
    ['[']={14,8,8,8,8,8,14}, ['\\']={16,16,8,4,2,1,1}, [']']={14,2,2,2,2,2,14},
    ['^']={4,10,17}, ['_']={0,0,0,0,0,0,31}, ['`']={8,4},
    ['a']={0,0,14,1,15,17,15}, ['b']={16,16,30,17,17,17,30},
    ['c']={0,0,15,16,16,16,15}, ['d']={1,1,15,17,17,17,15},
    ['e']={0,0,14,17,31,16,14}, ['f']={6,8,8,30,8,8,8},
    ['g']={0,0,15,17,15,1,14}, ['h']={16,16,30,17,17,17,17},
    ['i']={4,0,12,4,4,4,14}, ['j']={2,0,6,2,2,18,12},
    ['k']={16,16,18,20,24,20,18}, ['l']={12,4,4,4,4,4,14},
    ['m']={0,0,26,21,21,17,17}, ['n']={0,0,30,17,17,17,17},
    ['o']={0,0,14,17,17,17,14}, ['p']={0,0,30,17,30,16,16},
    ['q']={0,0,15,17,15,1,1}, ['r']={0,0,22,25,16,16,16},
    ['s']={0,0,15,16,14,1,30}, ['t']={8,8,30,8,8,8,6},
    ['u']={0,0,17,17,17,17,15}, ['v']={0,0,17,17,17,10,4},
    ['w']={0,0,17,17,21,21,10}, ['x']={0,0,17,10,4,10,17},
    ['y']={0,0,17,17,15,1,14}, ['z']={0,0,31,2,4,8,31},
    ['{']={2,4,4,8,4,4,2}, ['|']={4,4,4,4,4,4,4}, ['}']={8,4,4,2,4,4,8},
    ['~']={0,0,8,21,2}
};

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

void box(struct surface s, int x, int y, int w, int h, uint32_t color) {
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

void round_box(struct surface s, int x, int y, int w, int h, int radius, uint32_t color) {
    for (int i = 0; i < h; ++i) {
        const int edge = i < h - 1 - i ? i : h - 1 - i;
        int cut = 0;
        if (edge < radius) {
            const int d = radius - edge - 1;
            while ((radius - cut) * (radius - cut) + d * d > radius * radius) {
                ++cut;
            }
        }
        box(s, x + cut, y + i, w - 2 * cut, 1, color);
    }
}

/* Render supported accented Latin letters in the same style as ASCII. */
static const struct {
    uint32_t scalar;
    uint8_t rows[7];
} symbols[] = {
    {0xa1,{4,0,4,4,4,4,4}}, {0xa2,{4,15,20,20,20,15,4}},
    {0xa3,{6,9,8,28,8,8,31}}, {0xa4,{0,17,14,10,14,17}},
    {0xa5,{17,10,4,31,4,31,4}}, {0xa6,{4,4,4,0,4,4,4}},
    {0xa7,{14,16,28,18,14,2,28}}, {0xa8,{10}}, {0xa9,{14,17,21,25,21,17,14}},
    {0xab,{0,5,10,20,10,5}}, {0xac,{0,0,0,31,1,1}},
    {0xae,{14,17,29,25,21,17,14}}, {0xb0,{4,10,4}},
    {0xb2,{12,2,4,14}}, {0xb3,{14,4,2,12}}, {0xb4,{2,4}},
    {0xb5,{0,0,17,17,19,29,16}}, {0xb6,{15,29,29,13,5,5,5}},
    {0xb9,{4,12,4,14}}, {0xbb,{0,20,10,5,10,20}},
    {0xbc,{16,16,17,2,5,11,1}}, {0xbd,{16,16,17,2,7,9,7}},
    {0xbe,{24,8,25,2,5,11,1}}, {0xbf,{4,0,4,8,16,17,14}},
    {0xc6,{15,20,20,31,20,20,23}}, {0xd0,{28,18,17,29,17,18,28}},
    {0xd7,{0,17,10,4,10,17}}, {0xd8,{15,19,21,21,21,25,30}},
    {0xde,{16,30,17,17,30,16,16}}, {0xdf,{12,18,18,22,17,17,22}},
    {0xe6,{0,0,26,5,15,20,15}}, {0xf0,{10,4,10,1,15,17,14}},
    {0xf7,{0,4,0,31,0,4}}, {0xf8,{0,0,15,19,21,25,30}},
    {0xfe,{16,16,30,17,17,30,16}}, {0x1e9e,{14,17,18,22,17,17,22}},
    {0x2018,{4,8,8}}, {0x2019,{4,4,8}}, {0x20ac,{7,8,30,8,30,8,7}}
};

static const uint8_t *glyph_for(uint32_t scalar, uint8_t scratch[7]) {
    if (scalar < 128U) {
        return glyphs[scalar];
    }
    for (size_t i = 0; i < sizeof(symbols) / sizeof(symbols[0]); ++i) {
        if (symbols[i].scalar == scalar) {
            return symbols[i].rows;
        }
    }
    uint32_t base;
    uint32_t accent;
    if (!scene_latin_parts(scalar, &base, &accent)) {
        return 0;
    }
    const uint8_t *letter = glyphs[base];
    if (accent == 0xb8) {
        for (int i = 0; i < 6; ++i) {
            scratch[i] = letter[i + (i > 3)];
        }
        scratch[6] = 8;
        return scratch;
    }
    scratch[0] = accent == 0x27 ? 2 : accent == 0x60 ? 8 : accent == '"' ? 10 :
        accent == '~' ? 9 : accent == 0xb0 ? 6 : 4;
    scratch[1] = accent == 0x27 || accent == 0x60 ? 4 : accent == '"' ? 0 :
        accent == '~' ? 22 : accent == 0xb0 ? 6 : 10;
    static const int upper_rows[] = {0, 1, 3, 5, 6};
    for (int i = 0; i < 5; ++i) {
        scratch[i + 2] = letter[base < 'a' ? upper_rows[i] : i + 2];
    }
    return scratch;
}

static void bitmap(struct surface s, int x, int y, uint32_t scalar, int scale, uint32_t color) {
    const int cells = (int)cell_width(scalar);
    const int step = scale == 1 ? 2 : 1;
    const int dot = scale > 1 ? scale / 2 : 1;
    const int left = x + cells * (3 * scale - (4 * dot) / step);
    const int top = y + 4 * scale - (8 * dot) / step;
    static const uint8_t empty[32] = {0};
    const int slot = scalar > 0xffffU ? extra_glyph(scalar) : -1;
    const uint8_t *rows = scalar <= 0xffffU ? plane[scalar] : slot >= 0 ? extra[slot] : empty;
    int ink = 0;
    for (int row = 0; row < 16; ++row) {
        for (int bit = 0; bit < cells * 8; ++bit) {
            if (rows[row * cells + bit / 8] & (0x80U >> (bit % 8))) {
                box(s, left + (bit / step) * dot, top + (row / step) * dot, dot, dot, color);
                ink = 1;
            }
        }
    }
    if (!ink && scalar != 0x3000U && scalar != 0xa0U && scalar != 0x200bU) {
        box(s, left, top, 8 * cells * dot / step, dot, color);
        box(s, left, top + (16 / step - 1) * dot, 8 * cells * dot / step, dot, color);
        box(s, left, top, dot, 16 * dot / step, color);
        box(s, left + (8 * cells / step - 1) * dot, top, dot, 16 * dot / step, color);
    }
}

static void glyph_at(struct surface s, int x, int y, uint32_t scalar, int scale, uint32_t color) {
    uint8_t scratch[7];
    const uint8_t *glyph = glyph_for(scalar, scratch);
    if (glyph == 0) {
        bitmap(s, x, y, scalar, scale, color);
        return;
    }
    for (int row = 0; row < 7; ++row) {
        for (int bit = 0; bit < 5; ++bit) {
            if ((glyph[row] & (16U >> bit)) != 0) {
                box(s, x + bit * scale, y + row * scale, scale, scale, color);
            }
        }
    }
}

/* Scale one 8-pixel Arabic outline to the exact width of its logical
 * cells. The baseline reaches both edges, including at packet breaks.
 * A lam-alef occupies two independently editable cell positions. */
int positioned_glyph(struct surface s, const struct window_packet *p) {
    if (p->width < 1 || p->width > 2 || p->height > 3 || !p->key || p->key > CLUSTER_LIMIT ||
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
        const int width = 12 * (int)p->width;
        for (int row = 0; row < 16; ++row) {
            uint8_t bits = plane[glyph][row];
            if (row == 10) {
                if (p->height & 1U) {
                    bits |= 1;
                }
                if (p->height & 2U) {
                    bits |= 128;
                }
            }
            for (int col = 0; col < 8; ++col) {
                if (bits & (128U >> col)) {
                    const int left = col * width / 8;
                    box(s, x + left, y + row, (col + 1) * width / 8 - left, 1, p->color);
                }
            }
        }
    }
    for (unsigned i = 1; i < p->key; ++i) {
        if (values[i] != 0x200c && values[i] != 0x200d) {
            glyph_at(s, x, y, values[i], 2, p->color);
        }
    }
    return 1;
}

static int draw_cluster(struct surface s, int x, int y, const uint32_t *text, size_t n,
        int scale, uint32_t color) {
    struct glyphs run;
    const unsigned cells = shape_cluster(&run, text, n);
    for (size_t i = 0; i < run.count; ++i) {
        glyph_at(s, x + 6 * scale * run.column[i], y, run.value[i], scale, color);
    }
    return 6 * scale * (int)cells;
}

void label(struct surface s, int x, int y, const char *text, int scale, uint32_t color) {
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
                x += draw_cluster(s, x, y, cluster, n, scale, color);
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
        (void)draw_cluster(s, x, y, cluster, n, scale, color);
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
