#ifndef SCENE_BROWSER_H
#define SCENE_BROWSER_H

#include <scrollbar.h>
#include <text_run.h>

#define VIEW_W 620U
#define VIEW_H 374U
#define ROWS 6U
#define LOCATIONS 16U
#define LIST_X 116U
#define LIST_Y 93U
#define ROW_H 37U
#define LIST_LEFT 118U
#define LIST_RIGHT 606U
#define SCROLL_X 602U
#define PREVIEW_LIMIT 4096U
#define PREVIEW_ROWS 10U
#define EDIT_CELLS 41U
#define ADDRESS_CELLS 27U
#define ADDRESS_X 154U
#define FIELD_X 58U

enum action {
    BROWSE, NEW_FOLDER, NEW_FILE, RENAME, COPY, MOVE, REMOVE, PREVIEW,
    PARENT, ROOT, DATA, APPS, SHARED, RELOAD, PREVIOUS, NEXT, OPEN, CANCEL, CONFIRM, DETAILS,
    REVIEW, ACCEPT_COPY, ACCEPT_MOVE, GO_BACK, GO_FORWARD, ADDRESS
};

struct entry {
    char name[SCENE_FILENAME_CAP];
    struct scene_stat info;
};

struct editor {
    char bytes[SCENE_PATH_CAP];
    size_t cursor, anchor;
    int invalid, tracking;
    struct hit_row hits;
};

struct location {
    char path[SCENE_PATH_CAP];
    unsigned first, selected;
    int64_t revision;
};

struct browser {
    struct buttons buttons;
    struct location history[LOCATIONS];
    unsigned current, visits;
    char path[SCENE_PATH_CAP];
    struct entry rows[ROWS], choice;
    struct scrollbar scroll;
    unsigned first, count, selected, total, hot_row;
    int writable;
    int64_t revision;
    enum action mode;
    struct editor edit;
    int address;
    const char *notice;
    int error;
    uint8_t preview[PREVIEW_LIMIT];
    size_t size, offset;
    int binary;
    char source[SCENE_PATH_CAP];
    char destination[SCENE_PATH_CAP];
    struct scene_stat source_info;
};

static inline unsigned list_right(const struct browser *b) {
    return b->total > ROWS ? SCROLL_X : LIST_RIGHT;
}
static inline struct button_rect list_track(void) {
    return (struct button_rect){SCROLL_X, LIST_Y, VIEW_W - SCROLL_X, ROWS * ROW_H};
}
static inline int selection_visible(const struct browser *b) {
    return b->selected >= b->first && b->selected - b->first < b->count;
}
int read_directory(struct browser *b, unsigned first, unsigned selected);
int scroll_directory(struct browser *b, unsigned first);
void select_item(struct browser *b, unsigned index);
void paint_browser(struct browser *b);
static inline int editing(const struct browser *b) {
    return b->address || (b->mode >= NEW_FOLDER && b->mode <= MOVE);
}

static inline struct button_rect editor_rect(int address) {
    return address ? (struct button_rect){136, 8, 362, 32} : (struct button_rect){35, 184, 550, 46};
}

static inline size_t edit_first(const struct editor *e) {
    return e->cursor < e->anchor ? e->cursor : e->anchor;
}

static inline size_t edit_past(const struct editor *e) {
    return e->cursor > e->anchor ? e->cursor : e->anchor;
}
void select_name(struct editor *edit, const char *name, int stem);
void focus_next(struct browser *b, int reverse);
enum action hit_button(const struct browser *b, unsigned x, unsigned y);
void edit_name(struct editor *edit, const struct window_packet *event);
void paste_name(struct editor *edit, const char *add, size_t bytes);
void show_text(unsigned x, unsigned y, const char *text, unsigned cells, uint32_t color);
void show_tail(unsigned x, unsigned y, const char *text, unsigned cells, uint32_t color);
void show_editor(struct editor *edit, int address);
int binary_data(const struct browser *b);
size_t show_page(const struct browser *b, size_t offset, int draw);

#endif
