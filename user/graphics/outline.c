#include <cells.h>
#include <draw.h>
#include <scene.h>
#include <string.h>

/* SOF1 uses closed quadratic contours. The two low seven-bit coordinates
 * are fractions of the cell, the high bits mark controls and contour ends.
 * Offsets are point indices. Keep the reader independent of host libraries. */
#define CONTROL 0x4000U
#define END 0x8000U
#define MAX_POINTS 2400000U
#define MAX_WIDTH 144
#define MAX_HEIGHT 96
#define SUBROWS 8
#define CROSSINGS 128

static uint32_t offsets[65537];
static uint16_t points[MAX_POINTS];
static int loaded;

static int load(int fd) {
    struct {
        char magic[4];
        uint32_t count;
    } header;
    uint8_t tail;
    if (!read_exact(fd, &header, sizeof(header)) || memcmp(header.magic, "SOF1", 4) ||
            !header.count || header.count > MAX_POINTS ||
            !read_exact(fd, offsets, sizeof(offsets)) ||
            offsets[0] || offsets[65536] != header.count ||
            !read_exact(fd, points, header.count * sizeof(*points)) || read(fd, &tail, 1) != 0) {
        return 0;
    }
    for (unsigned i = 0; i < 65536; ++i) {
        const uint32_t a = offsets[i], b = offsets[i + 1];
        if (b < a || b > header.count || b - a > 512 || (b > a && !(points[b - 1] & END))) {
            return 0;
        }
    }
    return 1;
}

int outline_init(void) {
    const int fd = open("/share/fonts/outline.bin", SCENE_O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    const int ok = load(fd);
    loaded = close(fd) == 0 && ok;
    return loaded;
}

struct point {
    int x, y;
};

struct crossing {
    uint16_t x;
    int16_t winding;
};

/* The single compositor reuses this scratch space. No allocation takes
 * place while typing, dragging or repainting an IME panel. */
static struct crossing rows[MAX_HEIGHT * SUBROWS][CROSSINGS];
static unsigned counts[MAX_HEIGHT * SUBROWS];

static struct point unpack(uint16_t p, int width, int height) {
    return (struct point){(p & 127) * 2 * width, ((p >> 7) & 127) * 2 * height};
}

/* Coordinates are in 1/256 pixel units. Use the same half-open y interval
 * for both directions so that a shared vertex is counted exactly once. */
static int edge(struct point a, struct point b) {
    const int16_t winding = a.y < b.y ? 1 : -1;
    if (a.y > b.y) {
        const struct point tmp = a;
        a = b;
        b = tmp;
    }
    const int step = 256 / SUBROWS;
    const int top = (a.y + step / 2 - 1) / step;
    for (int i = top; i * step + step / 2 < b.y; ++i) {
        if (counts[i] == CROSSINGS) {
            return 0;
        }
        const int y = i * step + step / 2;
        const int x = (a.x * (b.y - y) + b.x * (y - a.y)) / (b.y - a.y);
        struct crossing *row = rows[i];
        unsigned j = counts[i]++;
        while (j && row[j - 1].x > x) {
            row[j] = row[j - 1];
            --j;
        }
        row[j] = (struct crossing){(uint16_t)x, winding};
    }
    return 1;
}

static int quadratic(struct point a, struct point control, struct point b) {
    struct point prev = a;
    for (int i = 1; i <= 8; ++i) {
        const int j = 8 - i;
        const struct point p = {
            (j * j * a.x + 2 * i * j * control.x + i * i * b.x + 32) / 64,
            (j * j * a.y + 2 * i * j * control.y + i * i * b.y + 32) / 64
        };
        if (!edge(prev, p)) {
            return 0;
        }
        prev = p;
    }
    return 1;
}

static int trace(unsigned pos, unsigned end, int w, int h) {
    while (pos < end) {
        if (points[pos] & CONTROL) {
            return 0;
        }
        const struct point first = unpack(points[pos++], w, h);
        struct point last = first, control = {0};
        int pending = 0;
        while (!(points[pos - 1] & END)) {
            const uint16_t raw = points[pos++];
            const struct point p = unpack(raw, w, h);
            if (raw & CONTROL) {
                if (pending) {
                    const struct point mid = {(control.x + p.x) / 2, (control.y + p.y) / 2};
                    if (!quadratic(last, control, mid)) {
                        return 0;
                    }
                    last = mid;
                }
                control = p;
                pending = 1;
            } else {
                if (!(pending ? quadratic(last, control, p) : edge(last, p))) {
                    return 0;
                }
                last = p;
                pending = 0;
            }
        }
        if (!(pending ? quadratic(last, control, first) : edge(last, first))) {
            return 0;
        }
    }
    return 1;
}

static int rasterize(uint8_t *mask, uint32_t scalar, int w, int h) {
    memset(counts, 0, (size_t)h * SUBROWS * sizeof(*counts));
    if (!trace(offsets[scalar], offsets[scalar + 1], w, h)) {
        return 0;
    }
    for (int y = 0; y < h; ++y) {
        unsigned area[MAX_WIDTH] = {0};
        for (int sample = y * SUBROWS; sample < (y + 1) * SUBROWS; ++sample) {
            int winding = 0, left = 0;
            for (unsigned i = 0; i < counts[sample]; ++i) {
                const struct crossing c = rows[sample][i];
                if (!winding) {
                    left = c.x;
                }
                winding += c.winding;
                if (!winding) {
                    while (left < c.x) {
                        const int next = (left / 256 + 1) * 256;
                        const int right = c.x < next ? c.x : next;
                        area[left / 256] += (unsigned)(right - left);
                        left = right;
                    }
                }
            }
        }
        for (int x = 0; x < w; ++x) {
            *mask++ = (uint8_t)((area[x] * 255 + 128 * SUBROWS) / (256 * SUBROWS));
        }
    }
    return 1;
}

/* Cache coverage, never colour. Highlighting, dark mode and transparency
 * use the same outlines. Reserve a separate pool for larger display sizes. */
const uint8_t *outline_mask(uint32_t scalar, int w, int h) {
    static uint8_t small[512][36 * 24], large[32][MAX_WIDTH * MAX_HEIGHT];
    static uint32_t keys[512 + 32];
    if (!loaded || scalar > 0xffff || offsets[scalar] == offsets[scalar + 1] ||
            w < 1 || w > MAX_WIDTH || h < 1 || h > MAX_HEIGHT) {
        return 0;
    }
    const uint32_t key = scalar | (uint32_t)w << 16 | (uint32_t)h << 24;
    const uint32_t hash = key * 2654435761U;
    const unsigned i = w * h <= 36 * 24 ? hash >> 23 : 512 + (hash >> 27);
    uint8_t *mask = i < 512 ? small[i] : large[i - 512];
    if (keys[i] != key) {
        keys[i] = 0;
        if (!rasterize(mask, scalar, w, h)) {
            return 0;
        }
        keys[i] = key;
    }
    return mask;
}
