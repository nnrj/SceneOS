#include "windows.h"

#include <scene/keys.h>
#include <scene/keymap.h>

enum { LEFT = 14, WIDTH = 336, ITEM = 50, HEADER = 56, FOOTER = 42, LIMIT = 19 };
static char query[LIMIT + 1];
static int length, caret, selected_all, selected, first;
static const char *failure;

static int capacity(void) {
    return clamp((screen.height - BAR - HEADER - FOOTER - 20) / ITEM, 1, app_count);
}

static int top(void) {
    return screen.height - BAR - 12 - HEADER - ITEM * capacity() - FOOTER;
}

static char lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
}

static int contains(const char *name) {
    if (!length) {
        return 1;
    }
    for (; *name; ++name) {
        int n = 0;
        while (n < length && lower(name[n]) == lower(query[n])) {
            ++n;
        }
        if (n == length) {
            return 1;
        }
    }
    return 0;
}

/* Resolve names and common commands only against the launcher catalog.
 * User input never becomes a path or a shell command. */
static int matches(int app) {
    static const char *const aliases[] = {
        [APP_TERMINAL] = "shell cmd", [APP_COUNTER] = "clicks",
        [APP_CALCULATOR] = "math", [APP_FILES] = "explorer browse",
        [APP_SETTINGS] = "preferences display"
    };
    return contains(applications[app].name) ||
        (app < (int)(sizeof(aliases) / sizeof(*aliases)) && aliases[app] && contains(aliases[app]));
}

static int result(int row) {
    for (int i = 0; i < app_count; ++i) {
        if (matches(i)) {
            if (!row) {
                return i;
            }
            --row;
        }
    }
    return -1;
}

static int result_count(void) {
    int count = 0;
    for (int i = 0; i < app_count; ++i) {
        count += matches(i);
    }
    return count;
}

static void select_row(int row) {
    selected = row;
    first = clamp(first, row - capacity() + 1, row);
    redraw = 1;
}

static void refilter(void) {
    query[length] = 0;
    selected_all = 0;
    failure = 0;
    select_row(0);
}

void start_reset(void) {
    length = caret = 0;
    refilter();
}

void start_failure(const char *reason) {
    failure = reason;
    redraw = 1;
}

int start_hit(void) {
    if (mx < LEFT + 10 || mx >= LEFT + WIDTH - 10) {
        return -1;
    }
    const int offset = my - top() - HEADER;
    return offset >= 0 && offset < capacity() * ITEM && offset % ITEM < ITEM - 4 ?
        result(first + offset / ITEM) : -1;
}

int start_field_hit(void) {
    if (my < top() + 10 || my >= top() + HEADER - 8 || mx < LEFT + 10 || mx >= LEFT + WIDTH - 10) {
        return 0;
    }
    return length && mx >= LEFT + WIDTH - 46 ? 2 : 1;
}

void start_field_click(int clear) {
    if (clear) {
        start_reset();
    } else {
        selected_all = 0;
        caret = clamp((mx - LEFT - 44 + 6) / 12, 0, length);
        redraw = 1;
    }
}

void start_hover(int app) {
    for (int i = 0; i < capacity(); ++i) {
        if (result(first + i) == app) {
            select_row(first + i);
            return;
        }
    }
}

static void search_field(int y, int hover, int held) {
    const int x = LEFT + 44;
    round_box(screen, LEFT + 10, y + 10, WIDTH - 20, 38, 8, style(0xffeaf4f7, 0xff213d56));
    const uint32_t ink = style(0xff143345, 0xffeaf3f3);
    const uint32_t muted = style(0xff466471, 0xffadc9de);
    round_box(screen, LEFT + 20, y + 20, 13, 13, 6, muted);
    round_box(screen, LEFT + 22, y + 22, 9, 9, 4, style(0xffeaf4f7, 0xff213d56));
    for (int i = 0; i < 6; ++i) {
        box(screen, LEFT + 30 + i, y + 30 + i, 2, 2, muted);
    }
    if (selected_all) {
        box(screen, x, y + 17, length * 12, 24, 0xff1b6784);
    }
    if (length) {
        label(screen, x, y + 21, query, 2, selected_all ? 0xffffffff : ink);
        const int cx = LEFT + WIDTH - 28;
        if (hover || held) {
            round_box(screen, cx - 14, y + 15, 28, 28, 6, held ? 0xff166470 : 0xff39718b);
        }
        for (int i = -5; i <= 5; ++i) {
            box(screen, cx + i, y + 28 + i, 2, 2, hover || held ? 0xffffffff : ink);
            box(screen, cx + i, y + 28 - i, 2, 2, hover || held ? 0xffffffff : ink);
        }
    } else {
        label(screen, x + 6, y + 21, "Search apps", 2, muted);
        sized_label(screen, LEFT + WIDTH - 76, y + 22, "Win+S", 14, muted);
    }
    if (!selected_all) {
        box(screen, x + caret * 12, y + 19, 2, 20, 0xff1da99d);
    }
}

void start_panel(int hover, int held, int clear_hot, int clear_down) {
    const int y0 = top();
    const int height = HEADER + ITEM * capacity() + FOOTER;
    for (int i = 10; i > 0; i -= 2) {
        round_box(screen, LEFT - i, y0 - i + 3, WIDTH + 2 * i, height + 2 * i, 16, 0x20031322);
    }
    round_box(screen, LEFT, y0, WIDTH, height, 12, style(0xff102b40, 0xff101c30));
    search_field(y0, clear_hot, clear_down);
    const int count = result_count();
    if (!count) {
        label(screen, LEFT + 24, y0 + HEADER + 18, "No matching apps", 2, 0xffc8dee6);
    }
    for (int i = 0; i < capacity() && first + i < count; ++i) {
        const int id = result(first + i);
        const struct application *app = &applications[id];
        const int y = y0 + HEADER + ITEM * i;
        const int active = selected == first + i;
        const uint32_t color = id == hover && held == id ? 0xff116365 :
            id == hover && held < 0 ? style(0xff345a6d, 0xff405d7a) :
            active ? style(0xff295064, 0xff33506e) : style(0xff18384d, 0xff1a2d42);
        round_box(screen, LEFT + 10, y, WIDTH - 20, ITEM - 4, 8, color);
        if (active) {
            round_box(screen, LEFT + 11, y + 11, 4, 24, 2, 0xff7fe5c4);
        }
        draw_app_icon(screen, id, LEFT + 21, y + 7, 32);
        label(screen, LEFT + 68, y + 16, app->name, 2, 0xfff0f8fb);
        const char *hint = id == APP_FILES ? "Win+E" : id == APP_SETTINGS ? "Win+I" :
            id == APP_TERMINAL ? "Win+1" : id == APP_COUNTER ? "Win+2" : "";
        sized_label(screen, LEFT + 254, y + 16, hint, 14, 0xffb7d3df);
    }
    sized_label(screen, LEFT + 20, y0 + height - 29,
        failure ? failure : "Enter  Open     Esc  Close", 14,
        failure ? 0xffffb699 : 0xffb6d3de);
}

static void remove_selection(void) {
    if (selected_all) {
        length = caret = 0;
        selected_all = 0;
    }
}

void start_key(uint32_t code, uint32_t modifiers, int repeat) {
    const int count = result_count();
    const int shift = (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0;
    const int ctrl = (modifiers & SCENE_KEY_MODIFIER_CONTROL) != 0;
    if (code == SCENE_KEY_ESCAPE) {
        if (!repeat) {
            launcher_toggle();
        }
    } else if (code == SCENE_KEY_UP || code == SCENE_KEY_DOWN || code == SCENE_KEY_TAB) {
        const int reverse = code == SCENE_KEY_UP || (code == SCENE_KEY_TAB && shift);
        if (count) {
            select_row((selected + (reverse ? count - 1 : 1)) % count);
        }
    } else if (code == SCENE_KEY_ENTER || code == SCENE_KEY_KP_ENTER) {
        if (!repeat && count) {
            open_app(result(selected));
        }
    } else if (code == SCENE_KEY_HOME || code == SCENE_KEY_END) {
        if (length) {
            caret = code == SCENE_KEY_END ? length : 0;
            selected_all = 0;
            redraw = 1;
        } else {
            select_row(code == SCENE_KEY_HOME ? 0 : count - 1);
        }
    } else if (code == SCENE_KEY_LEFT || code == SCENE_KEY_RIGHT) {
        const int right = code == SCENE_KEY_RIGHT;
        caret = selected_all ? (right ? length : 0) : clamp(caret + (right ? 1 : -1), 0, length);
        selected_all = 0;
        redraw = 1;
    } else if (ctrl && code == SCENE_KEY_A) {
        selected_all = length > 0;
        redraw = 1;
    } else if (code == SCENE_KEY_BACKSPACE || code == SCENE_KEY_DELETE) {
        if (selected_all || ctrl) {
            start_reset();
        } else if (code == SCENE_KEY_BACKSPACE ? caret > 0 : caret < length) {
            if (code == SCENE_KEY_BACKSPACE) {
                --caret;
            }
            --length;
            memmove(query + caret, query + caret + 1, (size_t)(length - caret));
            refilter();
        }
    } else if (!ctrl && !(modifiers & (SCENE_KEY_MODIFIER_ALT | SCENE_KEY_MODIFIER_ALTGR))) {
        /* The installed catalog has English names. Keep those names
         * reachable from non-Latin layouts without touching the IME. */
        uint32_t c = scene_key_symbol(composition.layout, code, modifiers);
        if (c > 127) {
            c = scene_key_symbol(SCENE_KEYBOARD_LAYOUT_US, code, modifiers);
        }
        if (c >= 32 && c <= 126 && (length < LIMIT || selected_all)) {
            remove_selection();
            memmove(query + caret + 1, query + caret, (size_t)(length - caret));
            query[caret++] = (char)c;
            ++length;
            refilter();
        }
    }
}
