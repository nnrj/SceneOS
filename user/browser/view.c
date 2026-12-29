#include "browser.h"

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
    {PARENT,"Up",10,9,47}, {RELOAD,"Refresh",505,9,104},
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

enum action hit_button(const struct browser *b, unsigned x, unsigned y) {
    for (const struct button *p = buttons(b); p->action; ++p) {
        if (hidden(b, p->action)) {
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
        const uint32_t ink = solid || side ? WHITE : danger ? WARN : INK;
        const char *caption = p->action == CONFIRM && danger ? "Delete" : p->label;
        window_fill(p->x, p->y, p->w, 30, bg);
        window_text(p->x + (p->w - (unsigned)strlen(caption) * 12U) / 2,
            p->y + 8, caption, 2, ink);
    }
}

static void listing(const struct browser *b) {
    window_fill(0, 0, VIEW_W, 48, style(0xffeaf0f3U, 0xff0c1a2aU));
    show_tail(72, 17, b->path, 35, INK);
    window_fill(0, 48, LIST_X, VIEW_H - 48, DARK);
    window_text(16, 62, "PLACES", 1, 0xff9ed8d3U);
    window_text(12, 323, b->writable ? "Writable" : "Read only", 1, 0xffb5d8e2U);
    char buf[21];
    window_text(13, 346, "Page", 1, WHITE);
    window_text(50, 346, number(b->first / ROWS + 1, buf), 1, WHITE);
    if (!b->count) {
        window_text(240, 187, b->revision < 0 ? "Refresh to retry" : "Empty folder", 2, SLATE);
    }
    for (unsigned i = 0; i < b->count; ++i) {
        const struct entry *entry = &b->rows[i];
        const unsigned y = LIST_Y + i * ROW_H;
        const int folder = entry->info.type == SCENE_FILE_DIRECTORY;
        window_fill(118, y, 488, ROW_H - 2U, i == b->selected ? TINT : FIELD);
        if (b->selected == i) {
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
        show_text(165, y + 10, entry->name, 29, INK);
        if (folder) {
            window_text(549, y + 14, "Folder", 1, SLATE);
        } else {
            const char *size = number(entry->info.size, buf);
            window_text(579U - (unsigned)strlen(size) * 6U, y + 14, size, 1, SLATE);
            window_text(584, y + 14, "B", 1, SLATE);
        }
    }
    window_fill(116, 320, 504, 1, 0xffcbdde4U);
    window_text(130, 355, "Enter  Open    Backspace  Up    F2  Rename    Del  Delete    F5  Refresh",
        1, SLATE);
}

static void prompt(const struct browser *b) {
    const char *caption = b->mode == MOVE ? "Move to path" :
        b->mode == COPY ? "Copy file to path" : b->mode == RENAME ? "Rename" :
        b->mode == NEW_FILE ? "New empty file" : "New folder";
    window_fill(0, 0, VIEW_W, 48, DARK);
    window_text(24, 17, caption, 2, WHITE);
    show_tail(40, 76, b->path, 44, SLATE);
    if (b->mode == RENAME || b->mode == COPY || b->mode == MOVE) {
        show_text(40, 112, b->rows[b->selected].name, 44, INK);
    }
    window_text(40, 158, (b->mode == MOVE || b->mode == COPY) ?
        "Destination including the new name" : "Name", 2, TEAL);
    window_fill(35, 184, 550, 46, 0xffd3e4e8U);
    window_fill(37, 186, 546, 42, FIELD);
    show_editor(&b->edit);
    window_text(40, 244, "Enter  Save    Esc  Cancel    Ctrl+C  Clear    F9  Pinyin", 1, SLATE);
}

static void inspect(const struct browser *b) {
    const struct entry *entry = &b->rows[b->selected];
    window_fill(0, 0, VIEW_W, 48, DARK);
    if (b->mode == REMOVE) {
        window_text(22, 17, "Permanently delete this item?", 2, WHITE);
        window_text(42, 313, "Y  Delete    Esc  Cancel", 1, WARN);
    } else {
        show_tail(106, 17, entry->name, 32, WHITE);
        const char *type = b->mode == DETAILS ?
            (entry->info.type == SCENE_FILE_DIRECTORY ? "Folder" : "File") :
            b->binary ? "Hex preview" : "Text preview";
        window_text(22, 58, type, 2, TEAL);
        char buf[21];
        window_text(242, 61, number(entry->info.size, buf), 1, INK);
        window_text(314, 61, "bytes", 1, SLATE);
        if (b->mode == PREVIEW && entry->info.size > b->size) {
            window_text(411, 61, "First 4096 bytes", 1, WARN);
        } else if (entry->info.flags & SCENE_FILE_READ_ONLY) {
            window_text(411, 61, "Read only", 1, SLATE);
        }
        window_text(22, 347, "Esc  Back     Left / Right  Change page", 1, SLATE);
        if (!b->size) {
            window_text(22, 86, "Empty file", 2, SLATE);
        }
    }
    const size_t next = show_page(b, b->offset, 1);
    if (next < b->size) {
        window_text(532, 347, "More >", 1, TEAL);
    }
}

void paint_browser(const struct browser *b) {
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
        window_text(22, 347, actions, 1, SLATE);
        window_text(202, 347, "Esc  Cancel    Left / Right  Change page", 1, SLATE);
    } else if (b->mode == PREVIEW || b->mode == DETAILS || b->mode == REMOVE) {
        inspect(b);
    } else {
        prompt(b);
    }
    controls(b);
    if (b->mode == BROWSE) {
        show_text(130, 330, b->notice ? b->notice : "Select a file or folder", 40,
            b->error ? WARN : TEAL);
    } else if (b->notice && b->mode != REVIEW) {
        show_text(40, 266, b->notice, 44, b->error ? WARN : TEAL);
    }
    window_control(WINDOW_COMMIT);
}
