#include "windows.h"

/* Sample the same geometry at the physical size of each use. The four
 * footprints cover the caption, taskbar, Start and desktop. No font or
 * scaled bitmaps are involved in an application mark. */
#define SIDE 72
struct mark {
    int size;
    uint32_t pixels[SIDE * SIDE];
};
static struct mark cache[APP_SETTINGS + 1][4];

static int rect(int x, int y, int left, int top, int right, int bottom, int radius) {
    if (x < left || x >= right || y < top || y >= bottom) {
        return 0;
    }
    int dx = x - left < right - 1 - x ? x - left : right - 1 - x;
    int dy = y - top < bottom - 1 - y ? y - top : bottom - 1 - y;
    if (dx >= radius || dy >= radius) {
        return 1;
    }
    dx = radius - dx;
    dy = radius - dy;
    return dx * dx + dy * dy <= radius * radius;
}

static int magnitude(int n) {
    return n < 0 ? -n : n;
}

static uint32_t sample(int app, int x, int y) {
    const uint32_t white = 0xffffffffU;
    if (app == APP_FILES) {
        if (rect(x, y, 2, 34, 94, 86, 10)) {
            return y < 38 ? 0xffffe69cU : y < 80 ? 0xffffbd45U : 0xffeba033U;
        }
        if (rect(x, y, 12, 24, 84, 56, 5)) {
            return white;
        }
        if (rect(x, y, 3, 10, 43, 45, 8) || rect(x, y, 3, 19, 93, 58, 9)) {
            return 0xffdc7f24U;
        }
        return 0;
    }
    if (!rect(x, y, 4, 4, 92, 92, 19)) {
        return 0;
    }
    if (app == APP_TERMINAL) {
        if (y < 27) {
            return rect(x, y, 19, 13, 26, 20, 3) || rect(x, y, 33, 13, 40, 20, 3) ?
                white : 0xff22a591U;
        }
        if (x >= 20 && x < 46 && magnitude(x + magnitude(y - 54) - 41) < 6) {
            return 0xff83f1d6U;
        }
        return rect(x, y, 49, 65, 76, 73, 2) ? white : 0xff102f41U;
    }
    if (app == APP_CALCULATOR) {
        if (rect(x, y, 18, 14, 78, 35, 5)) {
            return 0xffe0f4ffU;
        }
        if (rect(x, y, 62, 43, 78, 80, 5)) {
            return 0xff84ead3U;
        }
        if (x >= 18 && x < 56 && y >= 43 && y < 80 &&
                rect((x - 18) % 22, (y - 43) % 22, 0, 0, 16, 15, 4)) {
            return white;
        }
        return y < 42 ? 0xff6577cdU : 0xff414f9eU;
    }
    if (app == APP_SETTINGS) {
        const int a = magnitude(x - 48), b = magnitude(y - 48);
        const int radius = a * a + b * b;
        if (radius < 13 * 13) {
            return 0xff215b93U;
        }
        if (radius < 27 * 27 || (radius < 35 * 35 && (a < 8 || b < 8 || magnitude(a - b) < 10))) {
            return white;
        }
        return y < 48 ? 0xff4b98dbU : 0xff337abeU;
    }
    if (rect(x, y, 42, 21, 54, 75, 3) || rect(x, y, 21, 42, 75, 54, 3)) {
        return white;
    }
    return y < 48 ? 0xfff47d48U : applications[app].color;
}

static void rasterize(struct mark *icon, int app, int size) {
    icon->size = size;
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            unsigned r = 0, g = 0, b = 0, n = 0;
            for (int y = 0; y < 2; ++y) {
                for (int x = 0; x < 2; ++x) {
                    const uint32_t color = sample(app, (4 * i + 2 * x + 1) * 24 / size,
                        (4 * j + 2 * y + 1) * 24 / size);
                    if (color) {
                        ++n;
                        r += color >> 16 & 255U;
                        g += color >> 8 & 255U;
                        b += color & 255U;
                    }
                }
            }
            icon->pixels[j * size + i] = n ?
                ((n * 255U + 2U) / 4U << 24) | (r / n << 16) | (g / n << 8) | (b / n) : 0;
        }
    }
}

void draw_app_icon(struct surface dst, int app, int x, int y, int size) {
    const int left = pixel_x(dst, x), top = pixel_y(dst, y);
    const int side = scaled(size, dst.scale);
    if (side <= 0 || side > SIDE || app < 0 || app > APP_SETTINGS) {
        return;
    }
    struct mark *icon = &cache[app][size <= 22 ? 0 : size <= 26 ? 1 : size <= 32 ? 2 : 3];
    if (icon->size != side) {
        rasterize(icon, app, side);
    }
    dst = native_surface(dst);
    for (int row = 0; row < side; ++row) {
        const uint32_t *pixels = &icon->pixels[row * side];
        for (int i = 0; i < side;) {
            int end = i + 1;
            while (end < side && pixels[end] == pixels[i]) {
                ++end;
            }
            if (pixels[i]) {
                box(dst, left + i, top + row, end - i, 1, pixels[i]);
            }
            i = end;
        }
    }
}
