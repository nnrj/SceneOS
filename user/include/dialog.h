#ifndef SCENE_DIALOG_H
#define SCENE_DIALOG_H

#include <buttons.h>
#include <scene/keys.h>

/* A modal choice inside a client canvas at least 520 x 180. The caller
 * suspends all underlying controls and cancels previous button captures. */
enum dialog_action { DIALOG_NONE, DIALOG_SAVE, DIALOG_DISCARD, DIALOG_CANCEL };

struct dialog {
    uint32_t x, y;
    int focus;
    struct buttons buttons;
};

static inline struct dialog dialog_open(uint32_t width, uint32_t height) {
    return (struct dialog){.x = (width - 520U) / 2U, .y = (height - 180U) / 2U,
        .focus = DIALOG_CANCEL};
}

static inline struct button_rect dialog_button(const struct dialog *d, int i) {
    return (struct button_rect){d->x + 20U + 164U * (uint32_t)(i - 1), d->y + 122U, 152, 38};
}

static inline void dialog_draw(struct dialog *d, const char *title, const char *line1,
        const char *line2) {
    static const char *const labels[] = {"Save", "Discard", "Cancel"};
    const uint32_t ink = style(0xff142e40, 0xfff2f9ff);
    const uint32_t muted = style(0xff496374, 0xffbbd4e5);
    window_fill(d->x, d->y, 520, 180, style(0xff91aab7, 0xff567a8c));
    window_fill(d->x + 1, d->y + 1, 518, 178, style(0xfff8fafb, 0xff16263a));
    window_fill(d->x + 1, d->y + 1, 518, 4, style(0xff136a68, 0xff7fe5c4));
    window_text(d->x + 20, d->y + 23, title, 2, ink);
    window_text_size(d->x + 20, d->y + 57, line1, 14, muted);
    window_text_size(d->x + 20, d->y + 80, line2, 14, muted);
    d->buttons.focus = d->focus;
    for (int i = DIALOG_SAVE; i <= DIALOG_CANCEL; ++i) {
        const struct button_rect r = dialog_button(d, i);
        const int save = i == DIALOG_SAVE;
        const char *label = labels[i - 1];
        button_face(&d->buttons, i - 1, r, save ? 0xff136a68 : style(0xffdce8ee, 0xff32475f), save);
        window_text(r.x + 76U - (uint32_t)strlen(label) * 6U, r.y + 10U, label, 2,
            save ? 0xffffffff : ink);
    }
}

static inline int dialog_input(struct dialog *d, const struct window_packet *event, int *redraw) {
    *redraw = 0;
    if (event->operation == WINDOW_CONTROL) {
        int hit = -1;
        for (int i = DIALOG_SAVE; i <= DIALOG_CANCEL; ++i) {
            if (button_contains(dialog_button(d, i), event->x, event->y)) {
                hit = i - 1;
            }
        }
        return button_update(&d->buttons, event->key, hit, redraw) + 1;
    }
    if (event->operation == WINDOW_KEY) {
        const uint32_t key = event->key;
        if (key == 27) {
            return DIALOG_CANCEL;
        }
        if (d->buttons.held) {
            return DIALOG_NONE;
        }
        if (key == WINDOW_SAVE) {
            return DIALOG_SAVE;
        }
        if (key == '\n' || key == ' ') {
            return d->focus;
        }
        if (key == SCENE_SPECIAL_HOME || key == SCENE_SPECIAL_END) {
            d->focus = key == SCENE_SPECIAL_HOME ? DIALOG_SAVE : DIALOG_CANCEL;
        } else if (key == '\t' || key == SCENE_SPECIAL_LEFT || key == SCENE_SPECIAL_RIGHT) {
            const int back = key == SCENE_SPECIAL_LEFT ||
                (key == '\t' && (event->x & SCENE_KEY_MODIFIER_SHIFT));
            d->focus = 1 + button_tab(d->focus - 1, 3, back);
        } else {
            return DIALOG_NONE;
        }
        *redraw = 1;
    }
    return DIALOG_NONE;
}

#endif
