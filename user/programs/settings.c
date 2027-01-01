#include <preferences.h>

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
static int choice[ROWS];
static int selected;
static int button = 1;
static uint32_t version, maximum;
static int changed;
static const char *message = "Reading desktop state";
static int error;

static int enabled(int row, int i) {
    return row != 1 || 100U + (uint32_t)i * 25U <= maximum;
}

static void paint(void) {
    window_fill(0, 0, SETTINGS_WIDTH, SETTINGS_HEIGHT, PAPER);
    window_fill(0, 0, SETTINGS_WIDTH, 50, style(0xff16364a, 0xff0c1a2a));
    window_text(20, 17, "Display and input", 2, 0xffffffff);
    window_text(340, 21, "Arrows  Select   Enter  Apply   S  Save", 1, 0xffbbd4e5);
    for (int row = 0; row < ROWS; ++row) {
        const uint32_t y = 62U + (uint32_t)row * 42U;
        if (row == selected) {
            window_fill(0, y, 5, 34, ACCENT);
        }
        window_text(20, y + 10U, rows[row], 2, selected == row ? ACCENT : INK);
        for (int i = 0; i < counts[row]; ++i) {
            const uint32_t x = 164U + (uint32_t)i * spacing(row);
            const uint32_t width = spacing(row) - 8U;
            const int on = choice[row] == i;
            const char *s = labels[row][i];
            window_fill(x, y, width, 34, on ? 0xff136a68 : style(0xffe4edf2, 0xff273c54));
            const uint32_t color = !enabled(row, i) ? style(0xff94a5ae, 0xff687e93) :
                on ? 0xffffffff : INK;
            window_text(x + width / 2U - (uint32_t)strlen(s) * 6U, y + 10U, s, 2, color);
        }
    }
    window_text(20, 278, message, 2, error ? style(0xffae3c20, 0xffffb699) : MUTED);
    window_fill(0, 305, SETTINGS_WIDTH, 1, style(0xffd3e4e8, 0xff3c536b));
    for (int i = 0; i < BUTTONS; ++i) {
        const uint32_t x = 20U + (uint32_t)i * 182U;
        const int save = i == 2;
        window_fill(x, 318, 172, 36, save ? 0xff136a68 : style(0xffdce8ee, 0xff32475f));
        window_text(x + 86U - (uint32_t)strlen(actions[i]) * 6U, 329, actions[i], 2,
            save ? 0xffffffff : INK);
        if (selected == ROWS && i == button) {
            window_fill(x, 357, 172, 3, ACCENT);
        }
    }
    window_control(WINDOW_COMMIT);
}

static void choose(struct preferences p) {
    choice[0] = (int)p.theme;
    choice[1] = ((int)p.scale - 100) / 25;
    choice[2] = (int)p.layout - 1;
    choice[3] = (int)p.pinyin;
    choice[4] = (int)p.speed / 50 - 1;
}

static void state(const struct window_packet *p) {
    struct preferences next;
    memcpy(&next, p->text, sizeof(next));
    choose(next);
    maximum = p->width;
    version = p->x;
    error = p->key != 0;
    message = p->key == SCENE_EAGAIN ? "Changed elsewhere. Check before saving." :
        p->key == SCENE_EEXIST ? "File conflict. Check SCENE.CFG or SCENE.TMP." :
        p->key == SCENE_EACCES ? "Focus Settings to apply changes." :
        p->key == SCENE_EINVAL ? "Scale unavailable for this display." :
        error ? "Unable to apply or save settings." :
        p->color ? "Saved on data disk" : "Session only. Save to keep after restart.";
    changed = 0;
}

static void update(void) {
    message = "Unsaved changes. Apply to try this session.";
    changed = 1;
    error = 0;
}

static void action(int i) {
    if (!version) {
        return;
    }
    if (!i) {
        choose(DEFAULT_PREFERENCES);
        update();
        return;
    }
    struct preferences p = {(uint32_t)choice[0], 100U + (uint32_t)choice[1] * 25U,
        1U + (uint32_t)choice[2], (uint32_t)choice[3], 50U + (uint32_t)choice[4] * 50U};
    struct window_packet packet = {.operation = i == 2 ? WINDOW_SETTINGS_SAVE :
        WINDOW_SETTINGS_SET, .x = version};
    memcpy(packet.text, &p, sizeof(p));
    window_send(&packet);
    version = 0;
    error = 0;
    message = "Applying settings";
}

static void click(uint32_t x, uint32_t y) {
    if (x >= 20 && y >= 318 && y < 354 && (x - 20U) % 182U < 172) {
        const int i = (int)((x - 20U) / 182U);
        if (i < BUTTONS) {
            selected = ROWS;
            button = i;
            action(i);
        }
    } else if (x >= 164 && y >= 62 && (y - 62U) % 42U < 34) {
        const int row = (int)((y - 62U) / 42U);
        const int i = (int)((x - 164U) / spacing(row));
        if (row < ROWS && (x - 164U) % spacing(row) < spacing(row) - 8U &&
                i < counts[row] && enabled(row, i)) {
            selected = row;
            choice[row] = i;
            update();
        }
    }
}

static void key(uint32_t code, uint32_t modifiers) {
    if (code == '\t') {
        const int pos = selected == ROWS ? ROWS + button : selected;
        const int count = ROWS + BUTTONS;
        const int next = (pos + (modifiers & SCENE_KEY_MODIFIER_SHIFT ? count - 1 : 1)) % count;
        selected = next < ROWS ? next : ROWS;
        if (selected == ROWS) {
            button = next - ROWS;
        }
    } else if (code == SCENE_SPECIAL_UP || code == SCENE_SPECIAL_DOWN) {
        selected = (selected + (code == SCENE_SPECIAL_UP ? ROWS : 1)) % (ROWS + 1);
    } else if (code == SCENE_SPECIAL_LEFT || code == SCENE_SPECIAL_RIGHT) {
        const int direction = code == SCENE_SPECIAL_LEFT ? -1 : 1;
        if (selected == ROWS) {
            button = (button + BUTTONS + direction) % BUTTONS;
        } else {
            const int count = counts[selected];
            do {
                choice[selected] = (choice[selected] + count + direction) % count;
            } while (!enabled(selected, choice[selected]));
            update();
        }
    } else if (code == '\n' || (code == ' ' && selected == ROWS)) {
        action(selected == ROWS ? button : 1);
    } else if (code == 's' || code == 'S') {
        action(2);
    } else if (code == 27 && changed) {
        window_control(WINDOW_SETTINGS_GET);
    }
}

int main(void) {
    if (window_register(SETTINGS_WIDTH, SETTINGS_HEIGHT, WINDOW_THEMED) < 0) {
        puts("Open Settings from Start.");
        return 1;
    }
    choose(DEFAULT_PREFERENCES);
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
            state(&event);
        } else if (event.operation == WINDOW_INPUT_LOST) {
            version = 0;
            window_control(WINDOW_SETTINGS_GET);
        } else if (event.operation == WINDOW_CLICK && version) {
            click(event.x, event.y);
        } else if (event.operation == WINDOW_KEY && version) {
            key(event.key, event.x);
        } else if (event.operation != WINDOW_THEME) {
            continue;
        }
        paint();
    }
}
