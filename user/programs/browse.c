#include "../browser/browser.h"

#include <cells.h>
#include <clipboard.h>
#include <copy.h>
#include <path_tool.h>
#include <scene/keys.h>

static struct browser state;
static int closing;
static uint64_t last_progress;
static struct transfer incoming;
static struct file_drop dropped;

static void report(struct browser *b, int error, const char *success) {
    b->notice = error ? path_reason(error) : success;
    b->error = error;
}

/* Pages are always read from the live VFS. An intervening write invalidates
 * the whole page, including its indices. Never retry a mutation implicitly. */
static int read_page(struct browser *b) {
    const int64_t revision = fs_revision();
    if (revision < 0) {
        return (int)revision;
    }
    struct scene_stat dir;
    int result = getcwd(b->path, sizeof(b->path));
    if (result < 0 || (result = stat(".", &dir)) != 0) {
        return result;
    }
    b->writable = !(dir.flags & SCENE_FILE_READ_ONLY);
    b->count = 0;
    b->more = 0;
    for (unsigned i = 0; i <= ROWS; ++i) {
        char extra[SCENE_FILENAME_CAP];
        char *name = i == ROWS ? extra : b->rows[i].name;
        result = listdir_ex(".", b->first + i, name, SCENE_FILENAME_CAP);
        if (result <= 0) {
            break;
        }
        if (i == ROWS) {
            b->more = 1;
            break;
        }
        result = stat(name, &b->rows[i].info);
        if (result < 0) {
            break;
        }
        ++b->count;
    }
    if (revision != fs_revision()) {
        return -SCENE_EAGAIN;
    }
    if (result < 0) {
        return result;
    }
    b->revision = revision;
    return 0;
}

static void refresh(struct browser *b, size_t first, unsigned selected, int error, const char *text) {
    b->mode = BROWSE;
    b->address = 0;
    b->first = first;
    int result = read_page(b);
    if (!result && !b->count && b->first) {
        b->first = 0;
        result = read_page(b);
    }
    if (result) {
        b->revision = -1;
        b->count = 0;
        b->more = 0;
        b->writable = 0;
        error = result;
    }
    b->selected = !b->count ? 0 : selected < b->count ? selected : b->count - 1U;
    report(b, error, text);
}

/* Store only locations. Reopen through the live VFS on every visit. Row
 * indices are meaningful only within the same filesystem revision. */
static void remember(struct browser *b) {
    struct location *place = &b->history[b->current];
    memcpy(place->path, b->path, strlen(b->path) + 1U);
    place->first = b->first;
    place->selected = b->selected;
    place->revision = b->revision;
}

static void revisit(struct browser *b, int forward) {
    if (forward ? b->current + 1U >= b->visits : !b->current) {
        return;
    }
    const unsigned next = forward ? b->current + 1U : b->current - 1U;
    const struct location *place = &b->history[next];
    const int result = chdir(place->path);
    if (result) {
        report(b, result, 0);
        return;
    }
    remember(b);
    b->current = next;
    refresh(b, place->first, place->selected, 0, 0);
    if (b->revision >= 0 && b->revision != place->revision) {
        refresh(b, 0, 0, 0, 0);
    }
}

static void navigate(struct browser *b, const char *path, int64_t revision, unsigned index) {
    const int result = revision < 0 ? chdir(path) : fs_guarded(revision, SCENE_SYS_CHDIR, path, 0);
    if (result) {
        report(b, result, 0);
        return;
    }
    remember(b);
    refresh(b, index / ROWS * ROWS, index % ROWS, 0, 0);
    if (strcmp(b->path, b->history[b->current].path)) {
        if (b->current + 1U == LOCATIONS) {
            memmove(b->history, b->history + 1, (LOCATIONS - 1U) * sizeof(b->history[0]));
        } else {
            ++b->current;
        }
        b->visits = b->current + 1U;
    }
}

static void change_dir(struct browser *b, const char *path, int from_list) {
    navigate(b, path, from_list ? b->revision : -1, 0);
}

static void preview(struct browser *b, const struct entry *entry) {
    const int fd = fs_guarded(b->revision, SCENE_SYS_OPEN, entry->name, SCENE_O_STABLE);
    if (fd < 0) {
        report(b, fd, 0);
        return;
    }
    b->size = entry->info.size < PREVIEW_LIMIT ? (size_t)entry->info.size : PREVIEW_LIMIT;
    const int ok = read_exact(fd, b->preview, b->size);
    if (close(fd) || !ok) {
        report(b, -SCENE_EIO, 0);
        return;
    }
    b->binary = binary_data(b);
    b->offset = 0;
    b->mode = PREVIEW;
}

/* Typed paths use the same VFS and preview limits as a double-click.
 * Resolve the index, switch directory and open under the same revision. */
static void visit_address(struct browser *b) {
    if (b->edit.invalid) {
        return;
    }
    const char *path = b->edit.bytes;
    const int64_t revision = fs_revision();
    struct scene_stat info;
    const int result = !*path ? -SCENE_EINVAL : revision < 0 ? (int)revision : stat(path, &info);
    if (result) {
        report(b, result, 0);
        return;
    }
    if (info.type == SCENE_FILE_DIRECTORY) {
        navigate(b, path, revision, 0);
        return;
    }
    const int index = dir_index(path, revision);
    if (index < 0) {
        report(b, index, 0);
        return;
    }
    char parent[SCENE_PATH_CAP];
    size_t split = strlen(path);
    while (split && path[split - 1U] != '/') {
        --split;
    }
    if (split) {
        memcpy(parent, path, split);
        parent[split] = 0;
    }
    navigate(b, split ? parent : ".", revision, (unsigned)index);
    if (!b->address && !b->error) {
        if (b->revision != revision || b->first + b->selected != (unsigned)index ||
                b->selected >= b->count) {
            report(b, -SCENE_EAGAIN, 0);
        } else {
            preview(b, &b->rows[b->selected]);
        }
    }
}

static void page(struct browser *b, int forward) {
    if (b->mode == BROWSE) {
        if (forward && b->more) {
            refresh(b, b->first + ROWS, 0, 0, 0);
        } else if (!forward && b->first) {
            refresh(b, b->first - ROWS, ROWS - 1U, 0, 0);
        }
    } else if (b->mode == PREVIEW || b->mode == DETAILS || b->mode == REVIEW) {
        if (forward) {
            const size_t next = show_page(b, b->offset, 0);
            if (next < b->size) {
                b->offset = next;
            }
        } else {
            size_t i = 0;
            while (i < b->offset) {
                const size_t next = show_page(b, i, 0);
                if (next >= b->offset) {
                    break;
                }
                i = next;
            }
            b->offset = i;
        }
    }
}

static enum action button_event(struct browser *b, const struct window_packet *p, int *redraw) {
    const int hit = (int)hit_button(b, p->x, p->y) - 1;
    return (enum action)(button_update(&b->buttons, p->key, hit, redraw) + 1);
}

static int progress(uint64_t done) {
    struct window_packet p;
    for (unsigned i = 0; i < 16; ++i) {
        const int got = window_event(&p, 0);
        if (!got) {
            break;
        }
        if (got < 0 || p.operation == WINDOW_CLOSE) {
            closing = 1;
            return 0;
        }
        if (p.operation == WINDOW_COPY) {
            clipboard_reply(&p, 0);
        } else if (p.operation == WINDOW_DRAG_REQUEST) {
            drag_reply(&p, 0, -1);
        } else if (p.operation == WINDOW_THEME) {
            paint_browser(&state);
            last_progress = 0;
        }
        int repaint;
        if ((p.operation == WINDOW_KEY && p.key == 27) || p.operation == WINDOW_INPUT_LOST ||
            (p.operation == WINDOW_CONTROL && button_event(&state, &p, &repaint) == CANCEL)) {
            return 0;
        }
    }
    const uint64_t now = now_ns();
    const uint64_t size = state.mode == REVIEW ? state.source_info.size :
        state.rows[state.selected].info.size;
    if (size > 4096U && (!done || now - last_progress >= 100000000U)) {
        last_progress = now;
        window_fill(0, 140, VIEW_W, 155, style(0xfff8fafb, 0xff16263a));
        window_text(42, 174, "Copying    Esc to cancel", 2, style(0xff142e40, 0xfff2f9ff));
        window_fill(42, 215, 536, 12, 0xffdcdee6);
        const uint32_t width = (uint32_t)(done * 536U / size);
        if (width) {
            window_fill(42, 215, width, 12, 0xff136a68);
        }
        window_fill(0, 303, 332, 30, style(0xfff8fafb, 0xff16263a));
        window_fill(456, 303, 164, 30, style(0xfff8fafb, 0xff16263a));
        window_fill(0, 343, VIEW_W, 30, style(0xfff8fafb, 0xff16263a));
        window_control(WINDOW_COMMIT);
    }
    return 1;
}

static int single_name(const char *text) {
    if (!*text || !strcmp(text, ".") || !strcmp(text, "..")) {
        return 0;
    }
    for (; *text; ++text) {
        if (*text == '/') {
            return 0;
        }
    }
    return 1;
}

static void confirm(struct browser *b) {
    const struct entry *entry = &b->rows[b->selected];
    const char *target = b->edit.bytes;
    int error;
    const char *result;
    if (b->edit.invalid) {
        return;
    }
    if (b->mode != REMOVE && (!target[0] ||
        (b->mode != COPY && b->mode != MOVE && !single_name(target)))) {
        report(b, -SCENE_EINVAL, 0);
        return;
    }
    switch (b->mode) {
        case NEW_FOLDER:
            error = fs_guarded(b->revision, SCENE_SYS_MKDIR, target, 0);
            result = "Folder created";
            break;
        case NEW_FILE:
            error = fs_guarded(b->revision, SCENE_SYS_OPEN, target,
                SCENE_O_CREAT | SCENE_O_WRONLY | SCENE_O_EXCL);
            if (error >= 0) {
                error = close(error);
            }
            result = "File created";
            break;
        case RENAME:
        case MOVE:
            error = fs_guarded(b->revision, SCENE_SYS_RENAME, entry->name, (uintptr_t)target);
            result = b->mode == MOVE ? "Move complete" : "Rename complete";
            break;
        case COPY:
            error = copy_file(entry->name, target, b->revision, progress);
            result = "Copy complete";
            break;
        case REMOVE:
            error = fs_guarded(b->revision, entry->info.type == SCENE_FILE_DIRECTORY ?
                SCENE_SYS_RMDIR : SCENE_SYS_UNLINK, entry->name, 0);
            result = "Deleted";
            break;
        default: return;
    }
    if (error && b->mode != REMOVE && error != -SCENE_EAGAIN && fs_revision() == b->revision) {
        report(b, error, 0);
        return;
    }
    if (!closing) {
        if (error == -SCENE_EAGAIN) {
            b->mode = BROWSE;
            report(b, error, 0);
            return;
        }
        if (!error && b->mode == RENAME) {
            const int64_t revision = fs_revision();
            const int index = dir_index(target, revision);
            if (index >= 0) {
                refresh(b, (unsigned)index / ROWS * ROWS, (unsigned)index % ROWS, 0, result);
                if (b->revision != revision) {
                    report(b, -SCENE_EAGAIN, 0);
                }
                return;
            }
            error = index;
        }
        refresh(b, b->first, b->selected, error, result);
    }
}

static void transfer(struct browser *b, enum action action) {
    const int copy = action == ACCEPT_COPY;
    if ((copy && b->source_info.type == SCENE_FILE_DIRECTORY) ||
        (!copy && (b->source_info.flags & SCENE_FILE_READ_ONLY))) {
        return;
    }
    const int error = copy ? copy_file(b->source, b->destination, b->revision, progress) :
        fs_guarded(b->revision, SCENE_SYS_RENAME, b->source, (uintptr_t)b->destination);
    if (!closing) {
        refresh(b, b->first, b->selected, error, copy ? "Copy complete" : "Move complete");
    }
}

static void act(struct browser *b, enum action action) {
    if (action == BROWSE) {
        return;
    }
    if (action == ADDRESS && b->mode == BROWSE) {
        select_name(&b->edit, b->path, 0);
        b->address = 1;
        b->buttons = (struct buttons){0};
        report(b, 0, 0);
        return;
    }
    if (action == CANCEL) {
        b->address = 0;
        b->edit.tracking = 0;
        b->mode = BROWSE;
        report(b, 0, 0);
        return;
    }
    if (action == CONFIRM) {
        confirm(b);
        return;
    }
    if (action == NEXT || action == PREVIOUS) {
        page(b, action == NEXT);
        return;
    }
    if (b->mode == REVIEW && (action == ACCEPT_COPY || action == ACCEPT_MOVE)) {
        transfer(b, action);
        return;
    }
    if (b->mode != BROWSE) {
        return;
    }
    report(b, 0, 0);
    switch (action) {
        case GO_BACK: revisit(b, 0); return;
        case GO_FORWARD: revisit(b, 1); return;
        case PARENT: change_dir(b, "..", 0); return;
        case ROOT: change_dir(b, "/", 0); return;
        case DATA: change_dir(b, "/data", 0); return;
        case APPS: change_dir(b, "/bin", 0); return;
        case SHARED: change_dir(b, "/share", 0); return;
        case RELOAD: refresh(b, b->first, b->selected, 0, "Refreshed"); return;
        default: break;
    }
    const int create = action == NEW_FOLDER || action == NEW_FILE;
    if (b->revision < 0 || b->revision != fs_revision()) {
        report(b, -SCENE_EAGAIN, 0);
        return;
    }
    if (!create && b->count == 0) {
        report(b, -SCENE_ENOENT, 0);
        return;
    }
    const struct entry *entry = &b->rows[b->selected];
    if (action == OPEN) {
        if (entry->info.type == SCENE_FILE_DIRECTORY) {
            change_dir(b, entry->name, 1);
        } else {
            preview(b, entry);
        }
        return;
    }
    if (action == COPY) {
        if (entry->info.type == SCENE_FILE_DIRECTORY) {
            report(b, -SCENE_EISDIR, 0);
            return;
        }
    } else if (action != DETAILS && (!b->writable ||
            (!create && (entry->info.flags & SCENE_FILE_READ_ONLY)))) {
        report(b, -SCENE_EROFS, 0);
        return;
    }
    b->mode = action;
    b->edit = (struct editor){0};
    if (action == REMOVE || action == DETAILS) {
        b->size = strlen(entry->name);
        memcpy(b->preview, entry->name, b->size);
        b->offset = 0;
        b->binary = 0;
    } else if (action == RENAME) {
        select_name(&b->edit, entry->name, entry->info.type != SCENE_FILE_DIRECTORY);
    }
}

static void step(struct browser *b, int forward) {
    if (b->mode == BROWSE && b->count) {
        if (forward && b->selected + 1U < b->count) {
            ++b->selected;
            return;
        }
        if (!forward && b->selected) {
            --b->selected;
            return;
        }
    }
    page(b, forward);
}

static int append_name(char *path, const char *name) {
    size_t n = strlen(path);
    const size_t bytes = strlen(name);
    if (n + (n > 1) + bytes >= SCENE_PATH_CAP) {
        return -SCENE_ENAMETOOLONG;
    }
    if (n > 1) {
        path[n++] = '/';
    }
    memcpy(path + n, name, bytes + 1U);
    return 0;
}

static void offer(struct browser *b, const struct window_packet *event) {
    const int drag = event->operation == WINDOW_DRAG_REQUEST;
    if (drag && (b->mode != BROWSE || !b->count || event->x < 118U || event->x >= 606U ||
            event->y < LIST_Y || (event->y - LIST_Y) / ROW_H != b->selected)) {
        drag_reply(event, 0, -1);
        return;
    }
    if (!drag && editing(b)) {
        const size_t first = edit_first(&b->edit), past = edit_past(&b->edit);
        if (event->x && (b->edit.invalid || first == past)) {
            struct window_packet skip = {.operation = WINDOW_COPY_SKIP, .key = event->key};
            window_send(&skip);
            if (!b->address || b->edit.invalid) {
                b->edit = (struct editor){0};
                report(b, 0, 0);
            }
        } else if (first != past && !b->edit.invalid) {
            char selection[SCENE_PATH_CAP];
            memcpy(selection, b->edit.bytes + first, past - first);
            selection[past - first] = 0;
            clipboard_reply(event, selection);
        } else {
            clipboard_reply(event, b->edit.invalid ? 0 : b->edit.bytes);
        }
        return;
    }
    char path[SCENE_PATH_CAP];
    memcpy(path, b->path, strlen(b->path) + 1U);
    const int error = b->revision < 0 || b->revision != fs_revision() ? -SCENE_EAGAIN :
        b->count ? append_name(path, b->rows[b->selected].name) : 0;
    if (error) {
        report(b, error, 0);
    }
    if (drag || (b->count && b->mode == BROWSE)) {
        drag_reply(event, error ? 0 : path, b->revision);
    } else {
        clipboard_reply(event, error ? 0 : path);
    }
}

static int prepare(struct browser *b, const struct file_drop *drop) {
    if (b->revision < 0 || b->revision != drop->revision || b->revision != fs_revision()) {
        return -SCENE_EAGAIN;
    }
    if (!b->writable) {
        return -SCENE_EROFS;
    }
    const int current = drop->x == UINT32_MAX && drop->y == UINT32_MAX;
    if (!current && (drop->x < 118U || drop->x >= 606U || drop->y < LIST_Y || drop->y >= 320U)) {
        return -SCENE_EINVAL;
    }
    memcpy(b->destination, b->path, strlen(b->path) + 1U);
    const unsigned index = (drop->y - LIST_Y) / ROW_H;
    if (!current && index < b->count) {
        if (b->rows[index].info.type != SCENE_FILE_DIRECTORY) {
            return -SCENE_ENOTDIR;
        }
        const int error = append_name(b->destination, b->rows[index].name);
        if (error) {
            return error;
        }
    }
    memcpy(b->source, drop->path.text, drop->path.total + 1U);
    const char *name = b->source;
    for (const char *p = name; *p; ++p) {
        if (*p == '/') {
            name = p + 1;
        }
    }
    if (!single_name(name)) {
        return -SCENE_EINVAL;
    }
    int error = append_name(b->destination, name);
    if (error || !strcmp(b->source, b->destination)) {
        return error ? error : -SCENE_EEXIST;
    }
    error = stat(b->source, &b->source_info);
    if (error) {
        return error;
    }
    if (b->source_info.type == SCENE_FILE_DIRECTORY &&
            (b->source_info.flags & SCENE_FILE_READ_ONLY)) {
        return -SCENE_EROFS;
    }
    struct scene_stat target;
    error = stat(b->destination, &target);
    if (error != -SCENE_ENOENT) {
        return error ? error : -SCENE_EEXIST;
    }
    if (b->revision != fs_revision()) {
        return -SCENE_EAGAIN;
    }
    _Static_assert(2 * SCENE_PATH_CAP + 12 <= PREVIEW_LIMIT, "File review too large");
    b->mode = REVIEW;
    b->binary = 0;
    b->offset = 0;
    memcpy(b->preview, "From  ", 6);
    b->size = 6 + strlen(b->source);
    memcpy(b->preview + 6, b->source, b->size - 6);
    memcpy(b->preview + b->size, "\nTo    ", 7);
    b->size += 7;
    memcpy(b->preview + b->size, b->destination, strlen(b->destination));
    b->size += strlen(b->destination);
    return 0;
}

static void editor_status(struct browser *b) {
    b->notice = b->edit.invalid ? "Input rejected. Clear with Ctrl+C." : 0;
    b->error = b->edit.invalid;
}

static int track_editor(struct browser *b, const struct window_packet *p, int *redraw) {
    if (!editing(b)) {
        return 0;
    }
    struct editor *e = &b->edit;
    if (p->key == WINDOW_CONTROL_DOWN) {
        if (!button_contains(editor_rect(b->address), p->x, p->y)) {
            if (b->address) {
                act(b, CANCEL);
            }
            return 0;
        }
        e->tracking = 1;
        b->buttons = (struct buttons){0};
    }
    if (!e->tracking) {
        return 0;
    }
    *redraw = 0;
    const unsigned origin = b->address ? ADDRESS_X : FIELD_X;
    if (p->key != WINDOW_CONTROL_CANCEL && p->x != UINT32_MAX) {
        const size_t cursor = run_hit_gap(&e->hits, p->x < origin ? 0 : p->x - origin, 12U);
        *redraw = cursor != e->cursor || p->key == WINDOW_CONTROL_DOWN;
        e->cursor = cursor;
        if (p->key == WINDOW_CONTROL_DOWN) {
            e->anchor = cursor;
        }
    }
    if (p->key == WINDOW_CONTROL_UP || p->key == WINDOW_CONTROL_CANCEL) {
        e->tracking = 0;
    }
    return 1;
}

static void handle(struct browser *b, const struct window_packet *event) {
    if (event->operation == WINDOW_INPUT_LOST) {
        act(b, CANCEL);
        return;
    }
    if (event->operation == WINDOW_CONTEXT) {
        b->buttons = (struct buttons){0};
        if (event->key == WINDOW_CONTEXT_FIELD) {
            if (b->mode == BROWSE && !b->address) {
                act(b, ADDRESS);
            }
        } else if (b->mode == BROWSE) {
            b->address = 0;
            report(b, 0, 0);
            const unsigned index = (event->y - LIST_Y) / ROW_H;
            if (event->key == WINDOW_CONTEXT_ROW && index < b->count) {
                b->selected = index;
            } else if (event->key == WINDOW_CONTEXT_NEW) {
                act(b, NEW_FOLDER);
            } else if (event->key == WINDOW_CONTEXT_REFRESH) {
                act(b, RELOAD);
            } else if (index < b->count && index == b->selected) {
                switch (event->key) {
                    case WINDOW_CONTEXT_OPEN: act(b, OPEN); break;
                    case WINDOW_CONTEXT_RENAME: act(b, RENAME); break;
                    case WINDOW_CONTEXT_REMOVE: act(b, REMOVE); break;
                    case WINDOW_CONTEXT_DETAILS: act(b, DETAILS); break;
                    default: break;
                }
            }
        }
        return;
    }
    if (event->operation == WINDOW_POINTER) {
        if (b->address) {
            return;
        }
        const unsigned pressed = event->pointer.buttons & event->pointer.changed;
        b->buttons.focus = 0;
        if (b->mode == BROWSE && (pressed & (SCENE_BUTTON_SIDE | SCENE_BUTTON_EXTRA))) {
            revisit(b, (pressed & SCENE_BUTTON_EXTRA) != 0);
        } else if (event->pointer.wheel) {
            step(b, event->pointer.wheel < 0);
        }
        return;
    }
    if (event->operation == WINDOW_CLICK) {
        b->address = 0;
        b->buttons = (struct buttons){0};
        const unsigned index = (event->y - LIST_Y) / ROW_H;
        if (b->mode == BROWSE && event->x >= 118U && event->x < 606U &&
            event->y >= LIST_Y && index < b->count) {
            const int open = event->width == WINDOW_DOUBLE_CLICK && b->selected == index;
            b->selected = index;
            report(b, 0, 0);
            if (open) {
                act(b, OPEN);
            }
        }
        return;
    }
    const int key_event = event->operation == WINDOW_KEY;
    const uint32_t key = key_event ? event->key : 0;
    if (key == WINDOW_LOCATION) {
        act(b, ADDRESS);
        return;
    }
    if (key == '\t') {
        if (b->address) {
            act(b, CANCEL);
        }
        focus_next(b, (event->x & SCENE_KEY_MODIFIER_SHIFT) != 0);
        return;
    }
    const int focused = b->buttons.focus;
    if (key_event) {
        b->buttons.focus = 0;
    }
    if (key == 27) {
        act(b, CANCEL);
    } else if (key_event && (event->x & (SCENE_KEY_MODIFIER_ALT | SCENE_KEY_MODIFIER_ALTGR |
            SCENE_KEY_MODIFIER_CONTROL | SCENE_KEY_MODIFIER_SHIFT)) == SCENE_KEY_MODIFIER_ALT &&
            (key == SCENE_SPECIAL_LEFT || key == SCENE_SPECIAL_RIGHT ||
             key == SCENE_SPECIAL_UP || key == '\n')) {
        if (b->mode == BROWSE) {
            if (b->address && key == '\n') {
                return;
            }
            b->address = 0;
            act(b, key == SCENE_SPECIAL_LEFT ? GO_BACK : key == SCENE_SPECIAL_RIGHT ? GO_FORWARD :
                key == SCENE_SPECIAL_UP ? PARENT : DETAILS);
        } else if (key == SCENE_SPECIAL_LEFT && (b->mode == DETAILS || b->mode == PREVIEW)) {
            act(b, CANCEL);
        }
    } else if (key == WINDOW_NEW_FOLDER) {
        if (b->mode == BROWSE) {
            b->address = 0;
            act(b, NEW_FOLDER);
        }
    } else if (focused && (key == ' ' || key == '\n')) {
        if (key != '\n' || (b->mode != REMOVE && b->mode != REVIEW)) {
            act(b, (enum action)focused);
        }
    } else if (b->mode == REVIEW && (key == 'c' || key == 'm' || key == 'C' || key == 'M')) {
        act(b, key == 'c' || key == 'C' ? ACCEPT_COPY : ACCEPT_MOVE);
    } else if (b->mode == REMOVE) {
        if (key == 'y' || key == 'Y') {
            act(b, CONFIRM);
        }
    } else if (editing(b)) {
        if (key == '\n') {
            if (b->address) {
                visit_address(b);
            } else {
                act(b, CONFIRM);
            }
        } else if (key_event || event->operation == WINDOW_INSERT || event->operation == WINDOW_PASTE) {
            if (event->operation == WINDOW_PASTE) {
                paste_name(&b->edit, incoming.text, incoming.total);
            } else {
                edit_name(&b->edit, event);
            }
            editor_status(b);
        }
    } else if (key == SCENE_SPECIAL_UP || key == SCENE_SPECIAL_DOWN) {
        step(b, key == SCENE_SPECIAL_DOWN);
    } else if (key == SCENE_SPECIAL_PAGE_UP || key == SCENE_SPECIAL_LEFT) {
        page(b, 0);
    } else if (key == SCENE_SPECIAL_PAGE_DOWN || key == SCENE_SPECIAL_RIGHT) {
        page(b, 1);
    } else if (b->mode != BROWSE) {
        if (key == '\b' || key == '\n') {
            act(b, CANCEL);
        }
    } else {
        switch (key) {
            case '\n': act(b, OPEN); break;
            case '\b': act(b, PARENT); break;
            case SCENE_SPECIAL_RENAME: act(b, RENAME); break;
            case SCENE_SPECIAL_REFRESH: act(b, RELOAD); break;
            case SCENE_SPECIAL_DELETE: act(b, REMOVE); break;
            case SCENE_SPECIAL_HOME: refresh(b, 0, 0, 0, 0); break;
            case SCENE_SPECIAL_END: b->selected = b->count ? b->count - 1U : 0U; break;
            case 'n': act(b, NEW_FOLDER); break;
            case 'f': act(b, NEW_FILE); break;
            case 'i': act(b, DETAILS); break;
            case 'c': act(b, COPY); break;
            case 'm': act(b, MOVE); break;
        }
    }
}

int main(void) {
    if (window_register(VIEW_W, VIEW_H, WINDOW_ACCEPT_TEXT | WINDOW_CLIPBOARD |
            WINDOW_DRAG_SOURCE | WINDOW_DROP_TARGET | WINDOW_PASTE_FILE | WINDOW_THEMED |
            WINDOW_CONTROLS | WINDOW_ITEM_VIEW) < 0) {
        puts("Open Files from Start.");
        return 1;
    }
    if (!cells_init()) {
        return 2;
    }
    if (chdir("/data")) {
        (void)chdir("/");
    }
    state.visits = 1;
    refresh(&state, 0, 0, 0, 0);
    paint_browser(&state);
    while (!closing) {
        struct window_packet event;
        const int got = window_event(&event, now_ns() + 1000000000U);
        if (got < 0) {
            return 3;
        }
        if (!got) {
            continue;
        }
        if (event.operation == WINDOW_CLOSE) {
            return 0;
        }
        const enum action before = state.mode;
        if (event.operation == WINDOW_CONTROL) {
            int redraw;
            const int address = state.address;
            const enum action action = track_editor(&state, &event, &redraw) ? BROWSE :
                button_event(&state, &event, &redraw);
            if (!redraw && state.address == address) {
                continue;
            }
            if (event.key == WINDOW_CONTROL_UP) {
                state.buttons.focus = 0;
            }
            act(&state, action);
        } else if (event.operation == WINDOW_COPY || event.operation == WINDOW_DRAG_REQUEST) {
            offer(&state, &event);
        } else if (event.operation == WINDOW_DROP || event.operation == WINDOW_DROP_DATA) {
            if (drop_receive(&dropped, &event) != 1) {
                continue;
            }
            if (state.address && dropped.x != UINT32_MAX &&
                    !button_contains(editor_rect(1), dropped.x, dropped.y)) {
                act(&state, CANCEL);
            }
            if (editing(&state)) {
                paste_name(&state.edit, dropped.path.text, dropped.path.total);
                editor_status(&state);
            } else if (state.mode == BROWSE) {
                report(&state, prepare(&state, &dropped), 0);
            }
        } else {
            if (event.operation == WINDOW_PASTE && transfer_append(&incoming, &event) != 1) {
                continue;
            }
            handle(&state, &event);
        }
        if (before != state.mode || event.operation == WINDOW_INPUT_LOST) {
            state.buttons = (struct buttons){0};
        }
        if (!closing) {
            paint_browser(&state);
        }
    }
    return 0;
}
