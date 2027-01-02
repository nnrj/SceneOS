#include "browser.h"
#include <font.h>

#define SMALL 14U
#define ADVANCE FONT_ADVANCE(SMALL)

#define WHITE 0xffffffffU
#define FIELD style(WHITE, 0xff22384f)
#define PAPER style(0xfff8fafbU, 0xff16263aU)
#define INK style(0xff142e40U, 0xfff2f9ffU)
#define SLATE style(0xff496374U, 0xffbbd4e5U)
#define TEAL style(0xff136a68U, 0xff7fe5c4U)
#define DARK style(0xff16364aU, 0xff0c1a2aU)
#define TINT style(0xffd8f2ebU, 0xff285467U)
#define WARN style(0xffae3c20U, 0xffffb699U)

struct button {
    enum action action;
    const char *label;
    unsigned x, y, w;
};

static const struct button main_bar[] = {
    {GO_BACK,"",8,9,36}, {GO_FORWARD,"",48,9,36}, {PARENT,"Up",88,9,42},
    {RELOAD,"Refresh",505,9,104},
    {ROOT,"Root",9,84,96}, {DATA,"Data",9,124,96},
    {APPS,"Bin",9,164,96}, {SHARED,"Share",9,204,96},
    {PREVIOUS,"<",9,274,44}, {NEXT,">",61,274,44},
    {OPEN,"Open",118,50,60}, {NEW_FOLDER,"+Dir",183,50,60},
    {NEW_FILE,"+File",248,50,72}, {RENAME,"Rename",325,50,84},
    {COPY,"Copy",414,50,60}, {MOVE,"Move",479,50,60},
    {REMOVE,"Del",544,50,62}, {DETAILS,"Info",9,239,96}, {0}
};
static const struct button dialog[] = {
    {CANCEL,"Cancel",332,303,116}, {CONFIRM,"OK",456,303,120}, {0}
};
static const struct button preview[] = {
    {CANCEL,"Back",10,9,80}, {PREVIOUS,"<",511,9,44}, {NEXT,">",562,9,44}, {0}
};
static const struct button review[] = {
    {PREVIOUS,"<",511,9,44}, {NEXT,">",562,9,44},
    {ACCEPT_COPY,"Copy",22,303,92}, {ACCEPT_MOVE,"Move",126,303,92},
    {CANCEL,"Cancel",332,303,116}, {0}
};

static const struct button *buttons(const struct browser *b) {
    if (b->mode == REVIEW) {
        return review;
    }
    return b->mode == BROWSE ? main_bar :
        (b->mode == PREVIEW || b->mode == DETAILS) ? preview : dialog;
}

static int hidden(const struct browser *b, enum action action) {
    return (action == ACCEPT_COPY && b->source_info.type == SCENE_FILE_DIRECTORY) ||
        (action == ACCEPT_MOVE && (b->source_info.flags & SCENE_FILE_READ_ONLY));
}

static int disabled(const struct browser *b, enum action action) {
    if (b->mode != BROWSE) {
        return 0;
    }
    switch (action) {
        case GO_BACK: return !b->current;
        case GO_FORWARD: return b->current + 1U >= b->visits;
        case PREVIOUS: return !b->first;
        case NEXT: return b->first + b->count >= b->total;
        case NEW_FOLDER: case NEW_FILE: return !b->writable;
        case RENAME: case MOVE: case REMOVE:
            return !b->count || !b->writable || (b->choice.info.flags & SCENE_FILE_READ_ONLY);
        case COPY: return !b->count || b->choice.info.type == SCENE_FILE_DIRECTORY;
        case DETAILS: case OPEN: return !b->count;
        default: return 0;
    }
}

/* Include the list or the editor itself as the neutral focus stop. */
void focus_next(struct browser *b, int reverse) {
    int stops[sizeof(main_bar) / sizeof(main_bar[0])] = {0};
    int count = 1, at = 0;
    for (const struct button *p = buttons(b); p->action; ++p) {
        if (!hidden(b, p->action) && !disabled(b, p->action)) {
            if (b->buttons.focus == (int)p->action) {
                at = count;
            }
            stops[count++] = (int)p->action;
        }
    }
    b->buttons.focus = stops[button_tab(at, count, reverse)];
}

enum action hit_button(const struct browser *b, unsigned x, unsigned y) {
    if (b->mode == BROWSE && !b->address && button_contains(editor_rect(1), x, y)) {
        return ADDRESS;
    }
    for (const struct button *p = buttons(b); p->action; ++p) {
        if (hidden(b, p->action) || disabled(b, p->action)) {
            continue;
        }
        if (x >= p->x && x - p->x < p->w && y >= p->y && y - p->y < 30U) {
            return p->action;
        }
    }
    return BROWSE;
}

static const char *number(uint64_t value, char buf[21]) {
    char *p = buf + 20;
    *p = 0;
    do {
        *--p = (char)('0' + value % 10U);
        value /= 10U;
    } while (value);
    return p;
}

static void controls(const struct browser *b) {
    for (const struct button *p = buttons(b); p->action; ++p) {
        if (hidden(b, p->action)) {
            continue;
        }
        const int side = b->mode == BROWSE && p->x < LIST_X && p->y > 40U;
        const int danger = p->action == REMOVE || (p->action == CONFIRM && b->mode == REMOVE);
        const int solid = p->action == OPEN || p->action == CONFIRM || p->action == ACCEPT_COPY;
        const uint32_t bg = danger ? (solid ? 0xffae3c20U : style(0xffffe7dfU, 0xff6a3840U)) :
            solid ? 0xff136a68U : side ? 0xff234a60U : style(0xffdce8eeU, 0xff32475f);
        const int off = disabled(b, p->action);
        const uint32_t ink = off ? (side ? 0xff8ba7b6U : style(0xff78909f, 0xff8298ae)) :
            solid || side ? WHITE : danger ? WARN : INK;
        const char *caption = p->action == CONFIRM && danger ? "Delete" : p->label;
        const struct button_rect r = {p->x, p->y, p->w, 30};
        if (off) {
            window_fill(r.x, r.y, r.width, r.height, side ? 0xff1d4054U : style(0xffe7eef1, 0xff253a52));
        } else {
            button_face(&b->buttons, (int)p->action - 1, r, bg, solid || side);
        }
        if (p->action == GO_BACK || p->action == GO_FORWARD) {
            const uint32_t color = disabled(b, p->action) ? style(0xff93aebc, 0xff69879c) : ink;
            const int sign = p->action == GO_BACK ? 1 : -1;
            window_fill(p->x + 10, p->y + 14, 16, 2, color);
            for (int i = 0; i < 7; ++i) {
                const unsigned x = p->x + (unsigned)(17 - sign * (7 - i));
                window_fill(x, p->y + 14U - (unsigned)i, 2, 2, color);
                window_fill(x, p->y + 14U + (unsigned)i, 2, 2, color);
            }
            continue;
        }
        window_text(p->x + (p->w - (unsigned)strlen(caption) * 12U) / 2,
            p->y + 8, caption, 2, ink);
    }
}

/* Keep the name column fixed. Details always shows the exact byte count. */
static void file_size(uint64_t bytes, unsigned y) {
    static const char *const units[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    unsigned unit = 0;
    while (bytes >= 1000000U) {
        bytes /= 1024U;
        ++unit;
    }
    char buf[21];
    const char *size = number(bytes, buf);
    const unsigned suffix = 596U - (unsigned)strlen(units[unit]) * ADVANCE;
    window_text_size(suffix - ((unsigned)strlen(size) + 1U) * ADVANCE,
        y, size, SMALL, SLATE);
    window_text_size(suffix, y, units[unit], SMALL, SLATE);
}

static void listing(struct browser *b) {
    window_fill(0, 0, VIEW_W, 48, style(0xffeaf0f3U, 0xff0c1a2aU));
    const struct button_rect r = editor_rect(1);
    if (b->address) {
        window_fill(r.x, r.y, r.width, r.height, TEAL);
        window_fill(r.x + 2, r.y + 2, r.width - 4, r.height - 4, FIELD);
        show_editor(&b->edit, 1);
    } else {
        const int hot = b->buttons.hover == ADDRESS;
        window_fill(r.x, r.y, r.width, r.height, hot ? TEAL : style(0xffc7d9e1, 0xff355064));
        window_fill(r.x + 1, r.y + 1, r.width - 2, r.height - 2, FIELD);
        show_tail(142, 17, b->path, 29, INK);
    }
    window_fill(0, 48, LIST_X, VIEW_H - 48, DARK);
    window_text_size(16, 59, "PLACES", SMALL, 0xff9ed8d3U);
    window_text_size(12, 320, b->writable ? "Writable" : "Read only", SMALL, 0xffb5d8e2U);
    char buf[21];
    const char *count = number(b->total, buf);
    window_text_size(10, 346, "Items", SMALL, WHITE);
    window_text_size(110U - (unsigned)strlen(count) * ADVANCE, 346, count, SMALL, WHITE);
    if (!b->count) {
        window_text(240, 187, b->revision < 0 ? "Refresh to retry" : "Empty folder", 2, SLATE);
    }
    for (unsigned i = 0; i < b->count; ++i) {
        const struct entry *entry = &b->rows[i];
        const unsigned y = LIST_Y + i * ROW_H;
        const int folder = entry->info.type == SCENE_FILE_DIRECTORY;
        const int selected = b->selected == b->first + i;
        window_fill(LIST_LEFT, y, list_right(b) - LIST_LEFT, ROW_H - 2U, selected ? TINT : FIELD);
        if (b->hot_row == i + 1U) {
            window_fill(LIST_LEFT + 4U, y + ROW_H - 4U, list_right(b) - LIST_LEFT - 4U, 2,
                style(0xff8bc8cc, 0xff719eb8));
        }
        if (selected) {
            window_fill(118, y, 4, ROW_H - 2U, TEAL);
        }
        if (folder) {
            window_fill(133, y + 9, 10, 6, 0xffbd7825U);
            window_fill(133, y + 12, 20, 14, 0xffe6a53cU);
        } else {
            window_fill(136, y + 8, 14, 19, 0xff557ea4U);
            window_fill(139, y + 13, 8, 2, WHITE);
            window_fill(139, y + 18, 8, 2, WHITE);
        }
        show_text(165, y + 10, entry->name, 27, INK);
        if (folder) {
            window_text_size(536, y + 11, "Folder", SMALL, SLATE);
        } else {
            file_size(entry->info.size, y + 11);
        }
    }
    scrollbar_paint(&b->scroll, list_track(), b->total, ROWS, b->first);
    window_fill(116, 320, 504, 1, 0xffcbdde4U);
    window_text_size(130, 352, b->address ? "Ctrl+A  All    Ctrl+C  Copy    Ctrl+V  Paste" :
        b->writable ? "Ctrl+L  Path  F2  Rename  Ctrl+Shift+N  Folder" :
        "Ctrl+L  Path   Ctrl+C  Copy   Alt+Enter  Info", SMALL, SLATE);
}

static void prompt(struct browser *b) {
    const char *caption = b->mode == MOVE ? "Move to path" :
        b->mode == COPY ? "Copy file to path" : b->mode == RENAME ? "Rename" :
        b->mode == NEW_FILE ? "New empty file" : "New folder";
    window_fill(0, 0, VIEW_W, 48, DARK);
    window_text(24, 17, caption, 2, WHITE);
    show_tail(40, 76, b->path, 44, SLATE);
    if (b->mode == RENAME || b->mode == COPY || b->mode == MOVE) {
        show_text(40, 112, b->choice.name, 44, INK);
    }
    window_text(40, 158, (b->mode == MOVE || b->mode == COPY) ?
        "Destination including the new name" : "Name", 2, TEAL);
    window_fill(35, 184, 550, 46, 0xffd3e4e8U);
    window_fill(37, 186, 546, 42, FIELD);
    show_editor(&b->edit, 0);
    window_text_size(40, 242, "Enter  Save   Esc  Cancel   Ctrl+A  Select   F9  Pinyin", SMALL, SLATE);
}

static void inspect(const struct browser *b) {
    const struct entry *entry = &b->choice;
    window_fill(0, 0, VIEW_W, 48, DARK);
    if (b->mode == REMOVE) {
        window_text(22, 17, "Permanently delete this item?", 2, WHITE);
        window_text_size(42, 311, "Y  Delete    Esc  Cancel", SMALL, WARN);
    } else {
        show_tail(106, 17, entry->name, 32, WHITE);
        const char *type = b->mode == DETAILS ?
            (entry->info.type == SCENE_FILE_DIRECTORY ? "Folder" : "File") :
            b->binary ? "Hex preview" : "Text preview";
        window_text(22, 58, type, 2, TEAL);
        char buf[21];
        const char *size = number(entry->info.size, buf);
        const unsigned size_end = 186U + (unsigned)strlen(size) * ADVANCE;
        window_text_size(186, 59, size, SMALL, INK);
        window_text_size(size_end + ADVANCE, 59, "bytes", SMALL, SLATE);
        if (b->mode == PREVIEW && entry->info.size > b->size) {
            window_text_size(462, 59, "First 4096 B", SMALL, WARN);
        } else if (entry->info.flags & SCENE_FILE_READ_ONLY) {
            window_text_size(462, 59, "Read only", SMALL, SLATE);
        }
        window_text_size(22, 347, "Esc  Back     Left / Right  Change page", SMALL, SLATE);
        if (!b->size) {
            window_text(22, 86, "Empty file", 2, SLATE);
        }
    }
    const size_t next = show_page(b, b->offset, 1);
    if (next < b->size) {
        window_text_size(532, 347, "More >", SMALL, TEAL);
    }
}

void paint_browser(struct browser *b) {
    window_fill(0, 0, VIEW_W, VIEW_H, PAPER);
    if (b->mode == BROWSE) {
        listing(b);
    } else if (b->mode == REVIEW) {
        window_fill(0, 0, VIEW_W, 48, DARK);
        window_text(22, 17, "Transfer file or folder", 2, WHITE);
        window_text(22, 58, "Review both paths before continuing", 2, TEAL);
        if (show_page(b, b->offset, 1) < b->size) {
            window_text(509, 310, "More >", 2, SLATE);
        }
        const char *actions = b->source_info.type == SCENE_FILE_DIRECTORY ? "M  Move" :
            (b->source_info.flags & SCENE_FILE_READ_ONLY) ? "C  Copy file" : "C  Copy file    M  Move";
        window_text_size(22, 347, actions, SMALL, SLATE);
        window_text_size(294, 347, "Esc  Cancel    Left/Right  Page", SMALL, SLATE);
    } else if (b->mode == PREVIEW || b->mode == DETAILS || b->mode == REMOVE) {
        inspect(b);
    } else {
        prompt(b);
    }
    controls(b);
    if (b->mode == BROWSE) {
        const char *hint = b->address ? "Enter to go    Esc to cancel" :
            b->count && !selection_visible(b) ? "Selection off screen. Arrows to return." :
            "Double-click or press Enter to open";
        show_text(130, 330, b->notice ? b->notice : hint, 40,
            b->error ? WARN : TEAL);
    } else if (b->notice && b->mode != REVIEW) {
        show_text(40, 266, b->notice, 44, b->error ? WARN : TEAL);
    }
    if (b->mode == BROWSE || editing(b)) {
        const int list = b->mode == BROWSE;
        const struct button_rect r = editor_rect(list);
        const struct window_context context = {
            .flags = (list ? WINDOW_CONTEXT_LIST : 0U) |
                (editing(b) ? WINDOW_CONTEXT_EDITING : 0U) |
                (list && b->writable ? WINDOW_CONTEXT_WRITABLE : 0U),
            .list_height = list ? 320U - LIST_Y : 0U,
            .selected_y = selection_visible(b) ?
                LIST_Y + (b->selected - b->first) * ROW_H + ROW_H / 2U : UINT32_MAX,
            .field_x = r.x, .field_y = r.y, .field_width = r.width, .field_height = r.height
        };
        window_commit_items(LIST_LEFT, LIST_Y, list_right(b) - LIST_LEFT, list ? b->count * ROW_H : 0U, context);
    } else {
        window_control(WINDOW_COMMIT);
    }
}
