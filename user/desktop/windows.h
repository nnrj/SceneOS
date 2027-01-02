#ifndef SCENE_DESKTOP_WINDOWS_H
#define SCENE_DESKTOP_WINDOWS_H

#include <draw.h>
#include <window.h>

#define TITLE 38
#define BAR 58
#define WINDOWS 8
#define QUEUE 64
#define EVENT_LIMIT (QUEUE - 2)
#define PINNED 2
#define SNAP_LEFT 1
#define SNAP_RIGHT 2
#define APP_TERMINAL 0
#define APP_COUNTER 1
#define APP_CALCULATOR 2
#define APP_FILES 3
#define APP_SETTINGS 4

struct application {
    const char *name;
    const char *path;
    uint32_t color, accent;
    uint32_t legacy_width, legacy_height;
};

struct bounds {
    int x, y, width, height;
};

struct window {
    struct surface client;
    struct surface layer;
    int layer_focus, layer_overflow, layer_caption;
    uint32_t layer_theme;
    uint32_t *staging;
    size_t capacity;
    int min_width, min_height, maximized, snapped;
    struct bounds restore;
    uint32_t generation, awaiting;
    int pending_top, pending_end;
    int app;
    int x, y;
    uint64_t pid;
    int open, ready, minimized, shown_before_desktop, accepts_text, clipboard, closing;
    int drag_source, drop_target, paste_file;
    int themed, selectable, zoomable, controls, item_view, document;
    struct bounds items;
    struct window_context context;
    uint32_t theme;
    uint32_t settings_version, settings_status, settings_reply;
    struct window_packet events[QUEUE];
    int head, count;
    unsigned overflow;
};

extern const struct application applications[];
extern const int app_count;
extern struct window windows[WINDOWS];
extern int stacking[WINDOWS], window_count, focus;
extern struct surface screen;
extern int redraw, drag;
extern int menu;
extern int mx, my;
extern struct scene_composition composition;
extern struct pinyin ime;
void preferences_init(void);
uint32_t record_checksum(const void *data, size_t size);
int read_record(const char *path, void *data, size_t size, int64_t revision);
int save_record(const char *path, const char *staging, const void *next,
    const void *previous, size_t size);
void preferences_request(int id, const struct window_packet *p);
void preferences_input(void);
void preferences_sync(int id);
int output_init(int width, int height);
int output_change(uint32_t scale, uint32_t theme);
int output_fits(uint32_t scale);
uint32_t *client_buffer(size_t area);
int resize_window(int id, struct bounds target);
void notify_resize(struct window *w);
void toggle_maximize(int id);
void window_arrow(int id, uint32_t code);
int snap_width(int side, int available, int minimum);
int resize_edge(const struct window *w, int x, int y);
void begin_drag(int id, int edge);
void move_drag(int held);
void cancel_drag(void);
int resizing(void);
void resize_outline(void);
void paint_outline(struct bounds frame);
int system_active(void);
void system_cancel(void);
void system_open(int id, int x, int y);
void text_menu_open(int id, int x, int y);
void item_menu_open(int id, int x, int y);
int control_active(void);
void control_cancel(void);
void control_begin(int id, int x, int y);
void control_hover(int id, int x, int y);
int control_pointer(const struct scene_event *event);
void selection_begin(int id, int x, int y);
int selection_pointer(const struct scene_event *event);
void selection_cancel(void);
int selection_active(void);
int system_key(uint32_t code, uint32_t modifiers, int repeat);
void system_pointer(const struct scene_event *e);
void system_panel(void);
void resize_cursor(struct surface dst, int edges);
int cursor_left(void);
int cursor_top(void);
void output_pointer(int dx, int dy, uint32_t speed);
void output_absolute(int x, int y);
#define CURSOR_SIDE 32
#define CURSOR_PIXELS (48 * 48)
extern int pointer_x, pointer_y;
int window_hit(const struct window *w, int px, int py, int *x, int *y);
int frame_hit(const struct window *w, int *x, int *y);
void restore_caches(void);
void resize_ack(struct window *w, const struct window_packet *p);
void present(struct surface src, int x, int y, int w, int h, int dest_x, int dest_y);
void discard_layers(void);
void paint_background(void);
struct surface background_surface(void);
void release_layers(void);
extern int layered;
void copy_client(struct surface dst, int x, int y, const struct window *win, int top, int end);
void layer_commit(struct window *w, int top, int end);
int layer_preview(int id, struct scene_blit *image);
int switcher_active(void);
void switcher_cancel(void);
int switcher_key(uint32_t code, uint32_t modifiers, int repeat, int pressed);
int switcher_spatial(void);
void switcher_panel(void);
void switcher_pointer(const struct scene_event *event);
int switcher_frame(void);
void output_position(int *x, int *y, int *w, int *h);
void draw_window(struct surface dst, int id, int x, int y);
int caption_state(int id);
int compose_layers(int x, int y, int width, int height, int panel_y, const struct surface *cursor);
int review_active(void);
int history_open(void);
void review_service(void);
void review_paint(void);
void review_presented(void);
void review_idle(void);
void review_input(const struct scene_raw_event *raw);
void cancel_composition(void);
int codepoint_active(void);
void codepoint_cancel(void);
int codepoint_click(int x, int y);
int codepoint_key(uint32_t code, uint32_t modifiers, int repeat);
void codepoint_panel(void);
int clamp(int value, int lo, int hi);

int window_from_pid(uint64_t sender);
int launch(int app);
void activate(int id);
void minimize(int id);
int desktop_shown(void);
void show_desktop(void);
void request_close(int id);
void window_input_lost(int id);
void service(int id);
struct window_packet *enqueue(int id, uint32_t operation, uint32_t key, int x, int y);
void register_window(int id, const struct window_packet *request);

void draw_app_icon(struct surface dst, int app, int x, int y, int size);
void shortcuts_init(void);
void shortcuts_draw(struct surface dst);
void shortcuts_overlay(void);
int shortcuts_overlay_visible(void);
void shortcuts_tick(void);
void shortcuts_cancel(void);
int shortcuts_capture(void);
void shortcuts_leave(void);
void shortcuts_pointer(const struct scene_event *event);
int shortcuts_key(uint32_t code, uint32_t modifiers, int repeat);
void shortcuts_menu_open(int app, int x, int y);
void shortcuts_arrange(void);
void shortcuts_toggle(void);
int shortcuts_hidden(void);
void shortcuts_save(void);
void invalidate_background(void);
void open_app(int app);
void paint_launcher(int bar_y);
void start_reset(void);
void start_failure(const char *reason);
int start_hit(void);
int start_field_hit(void);
void start_field_click(int clear);
void start_hover(int app);
void start_panel(int hover, int held, int clear_hot, int clear_down);
void start_key(uint32_t code, uint32_t modifiers, int repeat);
void task_menu_open(int id, int app, int x, int y);
void taskbar_tick(void);
void taskbar_cancel(void);
int taskbar_preview(void);
int taskbar_key(uint32_t code, uint32_t modifiers, int repeat);
void draw_thumbnail(struct bounds dst, struct surface src);
void launcher_super(uint32_t code, int shift);
void launcher_toggle(void);
int launcher_pointer(const struct scene_event *e, uint32_t modifiers);
int launcher_capture(void);
void launcher_cancel(void);
void change_layout(void);
void toggle_pinyin(void);
int launcher_key(uint32_t code, uint32_t modifiers, int repeat);
int show_ime_hint(void);
int clipboard_key(uint32_t code, uint32_t modifiers, int repeat);
void clipboard_receive(uint64_t sender, const struct window_packet *p);
int clipboard_waiting(void);
void clipboard_service(void);
const char *clipboard_hint(void);
int clipboard_has_path(void);
void drag_click(int id, int x, int y);
void drag_forget_click(void);
void drag_cancel(void);
int drag_pointer(int x, int y, const struct scene_event *event);
int drag_badge(int x, int y);
int drag_waiting(void);
void drag_service(void);
void drag_receive(uint64_t sender, const struct window_packet *p);
struct transfer;
void send_drop(int id, const struct transfer *path, uint64_t revision, uint32_t x, uint32_t y);
#if defined(SCENEOS_PROGRAM_SELF_TEST)
int windows_test(void);
int clipboard_test(void);
int drag_test(void);
int preferences_test(void);
int output_test(void);
int codepoint_test(void);
#endif

#endif
