#include <preferences.h>
#include <dialog.h>

#define INK style(0xff142e40, 0xfff2f9ff)
#define MUTED style(0xff496374, 0xffbbd4e5)
#define PAPER style(0xfff8fafb, 0xff16263a)
#define ACCENT style(0xff136a68, 0xff7fe5c4)
#define ROWS 5
#define BUTTONS 3

static const char *const rows[] = {"Theme", "Scale", "Keyboard", "Pinyin", "Pointer"};
static const char *const labels[ROWS][4] = {
    {"Day", "Night"}, {"100%", "125%", "150%"}, {"US", "Intl", "DE", "AR"},
    {"Off", "On"}, {"Slow", "Normal", "Fast"}
};
static const char *const actions[] = {"Defaults", "Apply", "Save"};
static const int counts[] = {2, 3, 4, 2, 3};

static uint32_t spacing(int row) {
    return row == 2 ? 100U : 134U;
}
static struct buttons controls;
static struct button_rect area(int row, int i) {
    if (row == ROWS) {
        return (struct button_rect){20U + (uint32_t)i * 182U, 318, 172, 36};
    }
    const unsigned step = spacing(row);
    return (struct button_rect){164U + (uint32_t)i * step, 62U + (uint32_t)row * 42U, step - 8U, 34};
}

static int choice[ROWS];
static int selected;
static int button = 1;
static uint32_t version, maximum;
static int applied[ROWS];
static uint32_t pending;
static int close_after, saved;
static struct dialog confirm;

static int changed(void) {
    return memcmp(choice, applied, sizeof(choice)) != 0;
}

static const char *message = "Reading desktop state";
static int error;

static int enabled(int row, int i) {
    return row != 1 || 100U + (uint32_t)i * 25U <= maximum;
}

static void paint(void) {
    if (confirm.focus) {
        window_fill(0, 0, SETTINGS_WIDTH, SETTINGS_HEIGHT, style(0xffdae5ec, 0xff0c1a2a));
        dialog_draw(&confirm, "Save changes before closing?",
            "Save applies your changes and writes to disk.",
            "Discard keeps the current session settings.");
        window_control(WINDOW_COMMIT);
        return;
    }
    window_fill(0, 0, SETTINGS_WIDTH, SETTINGS_HEIGHT, PAPER);
    window_fill(0, 0, SETTINGS_WIDTH, 50, style(0xff16364a, 0xff0c1a2a));
    window_text(20, 17, "Display and input", 2, 0xffffffff);
    window_text_size(266, 18, "Enter  Apply    Ctrl+S  Save", 14, 0xffbbd4e5);
    for (int row = 0; row < ROWS; ++row) {
        const uint32_t y = 62U + (uint32_t)row * 42U;
        if (row == selected) {
            window_fill(0, y, 5, 34, ACCENT);
        }
        window_text(20, y + 10U, rows[row], 2, selected == row ? ACCENT : INK);
        for (int i = 0; i < counts[row]; ++i) {
            const struct button_rect rect = area(row, i);
            const int on = choice[row] == i;
            const char *s = labels[row][i];
            button_face(&controls, row * 4 + i, rect,
                on ? 0xff136a68 : style(0xffe4edf2, 0xff273c54), on);
            const uint32_t color = !enabled(row, i) ? style(0xff94a5ae, 0xff687e93) :
                on ? 0xffffffff : INK;
            window_text(rect.x + rect.width / 2U - (uint32_t)strlen(s) * 6U, y + 10U, s, 2, color);
        }
    }
    window_text(20, 278, message, 2, error ? style(0xffae3c20, 0xffffb699) : MUTED);
    window_fill(0, 305, SETTINGS_WIDTH, 1, style(0xffd3e4e8, 0xff3c536b));
    for (int i = 0; i < BUTTONS; ++i) {
        const struct button_rect rect = area(ROWS, i);
        const uint32_t x = rect.x;
        const int save = i == 2;
        button_face(&controls, ROWS * 4 + i, rect, save ? 0xff136a68 :
            style(0xffdce8ee, 0xff32475f), save);
        window_text(x + 86U - (uint32_t)strlen(actions[i]) * 6U, 329, actions[i], 2,
            save ? 0xffffffff : INK);
        if (selected == ROWS && i == button) {
            window_fill(x, 357, 172, 3, ACCENT);
        }
    }
    window_control(WINDOW_COMMIT);
}

static void unpack(int *values, struct preferences p) {
    values[0] = (int)p.theme;
    values[1] = ((int)p.scale - 100) / 25;
    values[2] = (int)p.layout - 1;
    values[3] = (int)p.pinyin;
    values[4] = (int)p.speed / 50 - 1;
}

static void update(void) {
    error = 0;
    message = changed() ? "Unsaved changes. Esc to undo." :
        saved ? "Saved on data disk" : "Session only. Save to keep after restart.";
}

static int state(const struct window_packet *p) {
    struct preferences next;
    memcpy(&next, p->text, sizeof(next));
    int values[ROWS];
    unpack(values, next);
    /* A pending edit owns just its row. F8 and F9 can update other rows
     * even while a dialog is open or a save is in flight. */
    for (int row = 0; row < ROWS; ++row) {
        if (!version || choice[row] == applied[row]) {
            choice[row] = values[row];
        }
        applied[row] = values[row];
    }
    maximum = p->width;
    version = p->x;
    saved = p->color != 0;
    if (pending && p->height != pending) {
        return 0;
    }
    pending = 0;
    update();
    if (p->key) {
        error = 1;
        message = p->key == SCENE_EAGAIN ? "Changed elsewhere. Check before saving." :
            p->key == SCENE_EEXIST ? "File conflict. Check SCENE.CFG or SCENE.TMP." :
            p->key == SCENE_EACCES ? "Focus Settings to apply changes." :
            p->key == SCENE_EINVAL ? "Scale unavailable for this display." :
            "Unable to apply or save settings.";
    }
    if (!changed()) {
        confirm = (struct dialog){0};
    }
    if (close_after) {
        close_after = 0;
        return !error && !changed();
    }
    return 0;
}

static void action(int i) {
    if (!version) {
        return;
    }
    if (!i) {
        unpack(choice, DEFAULT_PREFERENCES);
        update();
        return;
    }
    struct preferences p = {(uint32_t)choice[0], 100U + (uint32_t)choice[1] * 25U,
        1U + (uint32_t)choice[2], (uint32_t)choice[3], 50U + (uint32_t)choice[4] * 50U};
    struct window_packet packet = {.operation = i == 2 ? WINDOW_SETTINGS_SAVE :
        WINDOW_SETTINGS_SET, .x = version};
    memcpy(packet.text, &p, sizeof(p));
    window_send(&packet);
    pending = packet.operation;
    error = 0;
    message = "Applying settings";
}

static int hit(uint32_t x, uint32_t y) {
    for (int row = 0; row <= ROWS; ++row) {
        const int count = row == ROWS ? BUTTONS : counts[row];
        for (int i = 0; i < count; ++i) {
            if (enabled(row, i) && button_contains(area(row, i), x, y)) {
                return row * 4 + i;
            }
        }
    }
    return -1;
}

static void click(int index) {
    const int i = index % 4;
    selected = index / 4;
    if (selected == ROWS) {
        button = i;
        action(i);
    } else {
        choice[selected] = i;
        update();
    }
}

static void key(uint32_t code, uint32_t modifiers) {
    if (code == '\t') {
        const int pos = selected == ROWS ? ROWS + button : selected;
        const int count = ROWS + BUTTONS;
        const int next = button_tab(pos, count, (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0);
        selected = next < ROWS ? next : ROWS;
        if (selected == ROWS) {
            button = next - ROWS;
        }
    } else if (code == SCENE_SPECIAL_UP || code == SCENE_SPECIAL_DOWN) {
        selected = (selected + (code == SCENE_SPECIAL_UP ? ROWS : 1)) % (ROWS + 1);
    } else if (code == SCENE_SPECIAL_LEFT || code == SCENE_SPECIAL_RIGHT ||
            code == SCENE_SPECIAL_HOME || code == SCENE_SPECIAL_END || (code == ' ' && selected != ROWS)) {
        if (selected == ROWS) {
            button = button_step(button, BUTTONS, code);
        } else {
            int count = counts[selected];
            while (count > 1 && !enabled(selected, count - 1)) {
                --count;
            }
            choice[selected] = button_step(choice[selected], count, code);
            update();
        }
    } else if (code == '\n' || (code == ' ' && selected == ROWS)) {
        action(selected == ROWS ? button : 1);
    } else if (code == WINDOW_SAVE || code == 's' || code == 'S') {
        action(2);
    } else if (code == 27 && changed()) {
        memcpy(choice, applied, sizeof(choice));
        update();
    }
}

int main(void) {
    if (window_register(SETTINGS_WIDTH, SETTINGS_HEIGHT,
            WINDOW_THEMED | WINDOW_CONTROLS | WINDOW_DOCUMENT) < 0) {
        puts("Open Settings from Start.");
        return 1;
    }
    unpack(choice, DEFAULT_PREFERENCES);
    paint();
    for (;;) {
        struct window_packet event;
        const int got = window_event(&event, now_ns() + 1000000000U);
        if (got < 0) {
            return 2;
        }
        if (!got) {
            continue;
        }
        if (event.operation == WINDOW_CLOSE) {
            return 0;
        }
        if (event.operation == WINDOW_SETTINGS_STATE) {
            if (state(&event)) {
                return 0;
            }
        } else if (event.operation == WINDOW_CLOSE_REQUEST) {
            if (pending) {
                close_after = 1;
                continue;
            }
            if (!version || !changed()) {
                return 0;
            }
            if (confirm.focus) {
                continue;
            }
            controls = (struct buttons){0};
            confirm = dialog_open(SETTINGS_WIDTH, SETTINGS_HEIGHT);
        } else if (event.operation == WINDOW_INPUT_LOST) {
            controls = (struct buttons){0};
            confirm = (struct dialog){0};
            close_after = 0;
            pending = WINDOW_SETTINGS_GET;
            window_control(WINDOW_SETTINGS_GET);
        } else if (confirm.focus && event.operation != WINDOW_THEME) {
            int redraw;
            const int result = dialog_input(&confirm, &event, &redraw);
            if (result == DIALOG_DISCARD) {
                return 0;
            }
            if (result == DIALOG_SAVE || result == DIALOG_CANCEL) {
                confirm = (struct dialog){0};
                if (result == DIALOG_SAVE) {
                    action(2);
                    close_after = 1;
                }
            } else if (!redraw) {
                continue;
            }
        } else if (event.operation == WINDOW_CONTROL) {
            int redraw;
            const int index = button_update(&controls, event.key,
                version && !pending ? hit(event.x, event.y) : -1, &redraw);
            if (!redraw) {
                continue;
            }
            /* Row selection and the action underline already show focus. */
            controls.focus = 0;
            if (index >= 0) {
                click(index);
            }
        } else if (event.operation == WINDOW_KEY && version && !pending && !controls.held) {
            key(event.key, event.x);
        } else if (event.operation != WINDOW_THEME) {
            continue;
        }
        paint();
    }
}
