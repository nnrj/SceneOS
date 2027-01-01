#ifndef SCENE_BROWSER_H
#define SCENE_BROWSER_H

#include <buttons.h>

#define VIEW_W 620U
#define VIEW_H 374U
#define ROWS 6U
#define LOCATIONS 16U
#define LIST_X 116U
#define LIST_Y 93U
#define ROW_H 37U
#define PREVIEW_LIMIT 4096U
#define PREVIEW_ROWS 10U
#define EDIT_CELLS 41U

enum action {
    BROWSE, NEW_FOLDER, NEW_FILE, RENAME, COPY, MOVE, REMOVE, PREVIEW,
    PARENT, ROOT, DATA, APPS, SHARED, RELOAD, PREVIOUS, NEXT, OPEN, CANCEL, CONFIRM, DETAILS,
    REVIEW, ACCEPT_COPY, ACCEPT_MOVE, GO_BACK, GO_FORWARD
};

struct entry {
    char name[SCENE_FILENAME_CAP];
    struct scene_stat info;
};

struct editor {
    char bytes[SCENE_PATH_CAP];
    size_t cursor;
    int invalid;
};

struct location {
    char path[SCENE_PATH_CAP];
    size_t first;
    unsigned selected;
    int64_t revision;
};

struct browser {
    struct buttons buttons;
    struct location history[LOCATIONS];
    unsigned current, visits;
    char path[SCENE_PATH_CAP];
    struct entry rows[ROWS];
    size_t first;
    unsigned count, selected;
    int more, writable;
    int64_t revision;
    enum action mode;
    struct editor edit;
    const char *notice;
    int error;
    uint8_t preview[PREVIEW_LIMIT];
    size_t size, offset;
    int binary;
    char source[SCENE_PATH_CAP];
    char destination[SCENE_PATH_CAP];
    struct scene_stat source_info;
};

void paint_browser(const struct browser *b);
void focus_next(struct browser *b, int reverse);
enum action hit_button(const struct browser *b, unsigned x, unsigned y);
void edit_name(struct editor *edit, const struct window_packet *event);
void paste_name(struct editor *edit, const char *add, size_t bytes);
void show_text(unsigned x, unsigned y, const char *text, unsigned cells, uint32_t color);
void show_tail(unsigned x, unsigned y, const char *text, unsigned cells, uint32_t color);
void show_editor(const struct editor *edit);
int binary_data(const struct browser *b);
size_t show_page(const struct browser *b, size_t offset, int draw);

#endif
