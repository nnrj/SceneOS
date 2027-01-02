#ifndef SCENE_SCROLLBAR_H
#define SCENE_SCROLLBAR_H

#include <buttons.h>

/* Positions are item offsets, independent of pixel density and row height.
 * A track click pages on release. Thumb moves are live and cancellable. */
struct scrollbar {
    int hot, drag, page;
    unsigned origin, grab;
};

static inline struct button_rect scrollbar_thumb(struct button_rect track,
        unsigned total, unsigned visible, unsigned first) {
    if (total <= visible) {
        return track;
    }
    unsigned h = (unsigned)((uint64_t)track.height * visible / total);
    if (h < 24U) {
        h = track.height < 24U ? track.height : 24U;
    }
    const unsigned range = total - visible;
    const unsigned travel = track.height - h;
    const unsigned pos = (unsigned)(((uint64_t)first * travel + range / 2U) / range);
    return (struct button_rect){track.x, track.y + pos, track.width, h};
}

static inline void scrollbar_paint(const struct scrollbar *s, struct button_rect track,
        unsigned total, unsigned visible, unsigned first) {
    if (total <= visible) {
        return;
    }
    const struct button_rect thumb = scrollbar_thumb(track, total, visible, first);
    const unsigned pad = s->hot || s->drag ? 3U : 5U;
    const unsigned inset = track.width > 2U * pad ? pad : 0U;
    window_fill(track.x, track.y, track.width, track.height, style(0xffe4edf2, 0xff22384f));
    window_fill(thumb.x + inset, thumb.y, thumb.width - 2U * inset, thumb.height,
        s->drag ? style(0xff136a68, 0xff7fe5c4) : s->hot ? style(0xff318782, 0xff76c7cb) :
        style(0xff829ead, 0xff65859e));
}

static inline unsigned scrollbar_update(struct scrollbar *s, struct button_rect track,
        unsigned total, unsigned visible, unsigned first, const struct window_packet *p) {
    if (total <= visible) {
        *s = (struct scrollbar){0};
        return first;
    }
    const unsigned limit = total - visible;
    const struct button_rect thumb = scrollbar_thumb(track, total, visible, first);
    s->hot = p->key != WINDOW_CONTROL_CANCEL && button_contains(track, p->x, p->y);
    const int side = p->y < thumb.y ? -1 : p->y >= thumb.y + thumb.height;
    if (p->key == WINDOW_CONTROL_DOWN && s->hot) {
        s->origin = first;
        s->page = side;
        s->drag = !side;
        s->grab = s->drag ? p->y - thumb.y : 0;
    } else if (p->key == WINDOW_CONTROL_CANCEL) {
        if (s->drag) {
            first = s->origin;
        }
        *s = (struct scrollbar){0};
    } else if (s->drag) {
        const unsigned travel = track.height - thumb.height;
        if (p->y != UINT32_MAX && travel) {
            const unsigned pos = p->y > track.y + s->grab ? p->y - track.y - s->grab : 0;
            if (p->y == scrollbar_thumb(track, total, visible, s->origin).y + s->grab) {
                first = s->origin;
            } else {
                first = pos >= travel ? limit : (unsigned)(((uint64_t)pos * limit + travel / 2U) / travel);
            }
        } else if (p->key == WINDOW_CONTROL_UP) {
            first = s->origin;
        }
        if (p->key == WINDOW_CONTROL_UP) {
            s->drag = 0;
        }
    } else if (p->key == WINDOW_CONTROL_UP) {
        if (s->page && s->hot && side == s->page) {
            first = side < 0 ? (first < visible ? 0 : first - visible) :
                (limit - first < visible ? limit : first + visible);
        }
        s->page = 0;
    }
    return first;
}

#endif
