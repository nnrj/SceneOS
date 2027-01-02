#ifndef SCENE_BUTTONS_H
#define SCENE_BUTTONS_H

#include <window.h>

/* Each group owns a zero-initialized state. Public indices are zero based,
 * while zero in the state means that no control has that role. */
struct buttons {
    int hover, held, focus;
};

struct button_rect {
    uint32_t x, y, width, height;
};

static inline int button_contains(struct button_rect r, uint32_t x, uint32_t y) {
    return x >= r.x && y >= r.y && x - r.x < r.width && y - r.y < r.height;
}

static inline int button_tab(int current, int count, int reverse) {
    if (current < 0) {
        return reverse ? count - 1 : 0;
    }
    return (current + (reverse ? count - 1 : 1)) % count;
}

/* A contiguous group of enabled options. Home and End stay local to it. */
static inline int button_step(int current, int count, uint32_t key) {
    if (key == SCENE_SPECIAL_HOME) {
        return 0;
    }
    if (key == SCENE_SPECIAL_END) {
        return count - 1;
    }
    return button_tab(current, count, key == SCENE_SPECIAL_LEFT);
}

/* The client resolves only enabled controls. Never turn a stale release,
 * a press in empty space or a drag between neighbours into an action. */
static inline int button_update(struct buttons *b, unsigned kind, int hit, int *redraw) {
    const int hover = b->hover, held = b->held, focus = b->focus;
    int action = -1;
    b->hover = hit + 1;
    if (kind == WINDOW_CONTROL_DOWN) {
        b->held = b->hover;
    } else if (kind == WINDOW_CONTROL_UP) {
        if (held && held == b->hover) {
            b->focus = held;
            action = hit;
        }
        b->held = 0;
    } else if (kind == WINDOW_CONTROL_CANCEL) {
        b->held = b->hover = 0;
    }
    *redraw = hover != b->hover || held != b->held || focus != b->focus;
    return action;
}

/* Draw the feedback inside the same half-open bounds used for hit testing.
 * The edge gives even an accent-coloured button a visible pressed state. */
static inline void button_face(const struct buttons *b, int index, struct button_rect r,
        uint32_t fill, int accent) {
    const int hot = b->hover == index + 1 && (!b->held || b->held == b->hover);
    const int down = hot && b->held;
    if (hot) {
        const uint32_t border = down ? style(0xff075953, 0xff94f2d7) :
            style(0xff318782, 0xff76c7cb);
        const unsigned edge = down ? 3U : 2U;
        window_fill(r.x, r.y, r.width, r.height, border);
        fill = accent ? (down ? 0xff0b4c55U : 0xff147881U) :
            down ? style(0xffb7dedb, 0xff20465b) : style(0xffe0f3f0, 0xff3d5d77);
        window_fill(r.x + edge, r.y + edge, r.width - 2U * edge, r.height - 2U * edge, fill);
    } else {
        window_fill(r.x, r.y, r.width, r.height, fill);
    }
    if (b->focus == index + 1) {
        window_fill(r.x + 6, r.y + r.height - 6U, r.width - 12U, 3,
            accent ? 0xffffffffU : style(0xff136a68, 0xff7fe5c4));
    }
}

#endif
