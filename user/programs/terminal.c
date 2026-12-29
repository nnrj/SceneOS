#include <clipboard.h>
#include <scene/keys.h>
#include <text_run.h>
#include <scene/utf8.h>

#define ROWS 17U
#define COLS 48U
#define BG style(0xff102536U, 0xff091524U)
#define TEXT 0xffe3edf0U
#define MINT style(0xff79e1c2U, 0xff93e4ffU)
#define LINE_BYTES 4096U

/* Original scalars stay in edit and history, even when display uses NFC. */
struct output_cluster {
    uint32_t values[CLUSTER_LIMIT];
    unsigned count, cells;
};
static struct output_cluster lines[ROWS][COLS];
static struct grapheme output_state;
static unsigned line_length[ROWS];
static uint32_t line_color[ROWS];
static unsigned row;
static unsigned column;
static unsigned changed;
static uint32_t edit[LINE_BYTES];
static uint32_t history[LINE_BYTES];
static size_t history_size;
static size_t history_bytes;
static size_t length;
static size_t cursor;
static size_t anchor;
static struct transfer incoming;
static struct file_drop dropped;

static size_t first_selected(void) {
    return anchor < cursor ? anchor : cursor;
}

static size_t past_selected(void) {
    return anchor < cursor ? cursor : anchor;
}
static size_t line_bytes;
static int rejected;
static int warning_visible;
static uint8_t command[LINE_BYTES];
static size_t queued;
static size_t sent;
static int input;
static int output;
static uint64_t shell;
static struct scene_utf8_stream decoder;

static void newline(void) {
    if (row + 1U == ROWS) {
        memmove(lines, lines + 1, sizeof(lines) - sizeof(lines[0]));
        memmove(line_length, line_length + 1, sizeof(line_length) - sizeof(line_length[0]));
        memmove(line_color, line_color + 1, sizeof(line_color) - sizeof(line_color[0]));
        changed = 0;
    } else {
        ++row;
    }
    output_state = (struct grapheme){0};
    line_length[row] = 0;
    line_color[row] = TEXT;
    column = 0;
}

/* Preserve the last cluster across reads, including after a full row.
 * If an extension changes its width, reflow that entire cluster. */
static void append(uint32_t scalar) {
    if (scalar == '\n') {
        newline();
    } else if (scalar != '\r') {
        const uint32_t c = scalar >= 32 && scalar != 127 ? scalar : SCENE_UTF8_INVALID;
        struct output_cluster current = {0};
        if (!grapheme_step(&output_state, c) && line_length[row]) {
            current = lines[row][--line_length[row]];
            column -= current.cells;
        }
        if (current.count < CLUSTER_LIMIT) {
            current.values[current.count++] = c;
        } else {
            current.count = CLUSTER_LIMIT + 1U;
        }
        current.cells = cluster_width(current.values, current.count);
        if (column + current.cells > COLS) {
            const struct grapheme saved = output_state;
            newline();
            output_state = saved;
        }
        lines[row][line_length[row]++] = current;
        column += current.cells;
    }
}

static void banner(const char *text, uint32_t color) {
    line_color[row] = color;
    while (*text != 0) {
        append((uint8_t)*text++);
    }
    newline();
}

static void paint_line(unsigned i) {
    struct text_run run = {.x = 18, .y = 14U + i * 20U, .color = line_color[i]};
    for (unsigned j = 0; j < line_length[i]; ++j) {
        const struct output_cluster *cluster = &lines[i][j];
        run_add(&run, cluster->values, cluster->count, cluster->cells);
    }
    run_flush(&run);
}

static void paint_edit(void) {
    static uint8_t widths[LINE_BYTES];
    const unsigned available = COLS - column;
    size_t start = 0;
    unsigned left = 0;
    for (size_t i = 0; i < length;) {
        const size_t n = grapheme_next(edit + i, length - i);
        const unsigned width = cluster_width(edit + i, n);
        widths[i] = (uint8_t)width;
        memset(widths + i + 1, 0, n - 1);
        if (i < cursor) {
            left += width;
        }
        i += n;
    }
    while (start < cursor && left >= available) {
        left -= widths[start++];
    }
    while (start < cursor && !widths[start]) {
        ++start;
    }
    unsigned visible = 0;
    unsigned x = column, span = 0;
    size_t end = start;
    while (end < length && visible + widths[end] <= available) {
        if (end < first_selected()) {
            x += widths[end];
        } else if (end < past_selected()) {
            span += widths[end];
        }
        visible += widths[end++];
    }
    if (span) {
        window_fill(18U + x * 12U, 14U + row * 20U, span * 12U, 18, 0xff275573);
    }
    struct text_run run = {.x = 18U + column * 12U, .y = 14U + row * 20U, .color = MINT};
    for (size_t i = start; i < end;) {
        size_t next = i + 1;
        while (next < end && !widths[next]) {
            ++next;
        }
        run_add(&run, edit + i, next - i, widths[i]);
        i = next;
    }
    run_flush(&run);
    window_fill(18U + (column + left) * 12U, 30U + row * 20U, 10, 2, MINT);
}

static void paint(void) {
    if (column == COLS && length) {
        newline();
    }
    const unsigned top = 14U + changed * 20U;
    window_fill(0, top, TERMINAL_W, (row - changed + 1U) * 20U, BG);
    for (unsigned i = changed; i <= row; ++i) {
        paint_line(i);
    }
    paint_edit();
    if (rejected != warning_visible) {
        window_fill(0, TERMINAL_H - 19U, TERMINAL_W, 19, BG);
        if (rejected) {
            window_text(18, TERMINAL_H - 18U, "Input rejected. Esc to clear line.", 2, 0xffffb699);
        }
        warning_visible = rejected;
    }
    window_control(WINDOW_COMMIT);
    changed = row;
}

static size_t encoded_size(uint32_t scalar) {
    uint8_t bytes[4];
    return scene_text_input_encode_utf8(scalar, bytes, sizeof(bytes));
}

static size_t selected_bytes(void) {
    size_t bytes = 0;
    for (size_t i = first_selected(); i < past_selected(); ++i) {
        bytes += encoded_size(edit[i]);
    }
    return bytes;
}

static void remove_selection(void) {
    const size_t first = first_selected();
    const size_t end = past_selected();
    if (first < end) {
        line_bytes -= selected_bytes();
        memmove(edit + first, edit + end, (length - end) * sizeof(*edit));
        length -= end - first;
        cursor = anchor = first;
    }
}

static void copy_edit(const struct window_packet *event) {
    char text[LINE_BYTES];
    size_t bytes = 0;
    const size_t end = cursor == anchor ? length : past_selected();
    for (size_t i = cursor == anchor ? 0 : first_selected(); i < end; ++i) {
        bytes += scene_text_input_encode_utf8(edit[i], (uint8_t *)text + bytes,
            sizeof(text) - bytes - 1U);
    }
    text[bytes] = 0;
    clipboard_reply(event, rejected ? 0 : text);
}

static void edit_key(uint32_t key, int extend) {
    if (rejected && key != 27 && key != 3) {
        return;
    }
    if (key == 1) {
        anchor = 0;
        cursor = length;
        return;
    }
    if (key == SCENE_SPECIAL_HOME || key == SCENE_SPECIAL_END ||
            key == SCENE_SPECIAL_LEFT || key == SCENE_SPECIAL_RIGHT) {
        if (key == SCENE_SPECIAL_HOME || key == SCENE_SPECIAL_END) {
            cursor = key == SCENE_SPECIAL_HOME ? 0 : length;
        } else if (!extend && cursor != anchor) {
            cursor = key == SCENE_SPECIAL_LEFT ? first_selected() : past_selected();
        } else if (key == SCENE_SPECIAL_LEFT && cursor) {
            cursor = grapheme_previous(edit, cursor);
        } else if (key == SCENE_SPECIAL_RIGHT && cursor < length) {
            cursor += grapheme_next(edit + cursor, length - cursor);
        }
        if (!extend) {
            anchor = cursor;
        }
        return;
    }
    if (key == '\n') {
        if (length != 0) {
            memcpy(history, edit, length * sizeof(*edit));
            history_size = length;
            history_bytes = line_bytes;
        }
        for (size_t i = 0; i < length; ++i) {
            append(edit[i]);
            queued += scene_text_input_encode_utf8(edit[i], command + queued,
                sizeof(command) - queued - 1U);
        }
        newline();
        command[queued++] = '\n';
        sent = 0;
        line_bytes = length = cursor = 0;
    } else if ((key == '\b' || key == SCENE_SPECIAL_DELETE) && anchor != cursor) {
        remove_selection();
    } else if ((key == '\b' && cursor != 0) ||
               (key == SCENE_SPECIAL_DELETE && cursor < length)) {
        anchor = key == '\b' ? grapheme_previous(edit, cursor) :
            cursor + grapheme_next(edit + cursor, length - cursor);
        remove_selection();
    } else if (key == SCENE_SPECIAL_UP) {
        cursor = length = history_size;
        line_bytes = history_bytes;
        memcpy(edit, history, length * sizeof(*edit));
    } else if (key == 3 || key == 27 || key == SCENE_SPECIAL_DOWN) {
        length = cursor = line_bytes = 0;
        rejected = 0;
    } else if (key >= 32 && key != 127) {
        const size_t size = encoded_size(key);
        if (size == 0) {
            return;
        }
        if (line_bytes - selected_bytes() + size >= sizeof(command)) {
            rejected = 1;
            return;
        }
        remove_selection();
        memmove(edit + cursor + 1U, edit + cursor, (length - cursor) * sizeof(*edit));
        edit[cursor++] = key;
        ++length;
        line_bytes += size;
    }
    anchor = cursor = grapheme_ceil(edit, length, cursor);
}

/* Reject the whole commit on invalid UTF-8, control characters or a full
 * line. An IME cannot synthesize Enter or a terminal editing action. */
static int insert_text(const char *text, size_t capacity) {
    struct scene_utf8_stream stream = {0};
    static uint32_t scalars[LINE_BYTES];
    if (capacity > LINE_BYTES) {
        return 0;
    }
    size_t count = 0;
    size_t bytes = 0;
    while (bytes < capacity && text[bytes]) {
        uint32_t decoded[2];
        const size_t n = scene_utf8_feed(&stream, (uint8_t)text[bytes++], decoded);
        if (n != 0) {
            if (n != 1U || decoded[0] == SCENE_UTF8_INVALID || decoded[0] < 32U ||
                (decoded[0] >= 127U && decoded[0] < 160U)) {
                return 0;
            }
            scalars[count++] = decoded[0];
        }
    }
    if (!count || bytes == capacity || stream.remaining ||
        bytes + line_bytes - selected_bytes() >= sizeof(command)) {
        return 0;
    }
    remove_selection();
    memmove(edit + cursor + count, edit + cursor, (length - cursor) * sizeof(*edit));
    memcpy(edit + cursor, scalars, count * sizeof(*edit));
    length += count;
    anchor = cursor = grapheme_ceil(edit, length, cursor + count);
    line_bytes += bytes;
    return 1;
}

/* Insert exactly one shell word at an unquoted argument boundary. Reject
 * ambiguous quote contexts, including a backslash before the selection. */
static int drop_path(const char *path) {
    const size_t pos = first_selected();
    const size_t end = past_selected();
    uint32_t quote = 0;
    int boundary = 1;
    for (size_t i = 0; i < pos; ++i) {
        const uint32_t c = edit[i];
        if (c == '\\' && quote != '\'') {
            if (++i == pos) {
                return 0;
            }
            boundary = 0;
        } else if (quote && quote == c) {
            quote = 0;
            boundary = 0;
        } else if (!quote && (c == '\'' || c == '"')) {
            quote = c;
        } else {
            boundary = c == ' ' || c == '|' || c == '<' || c == '>';
        }
    }
    if (quote) {
        return 0;
    }
    char word[SCENE_PATH_CAP * 2U + 4U];
    size_t n = 0;
    if (!boundary) {
        word[n++] = ' ';
    }
    word[n++] = '"';
    for (size_t i = 0; path[i]; ++i) {
        if (path[i] == '"' || path[i] == '\\') {
            word[n++] = '\\';
        }
        word[n++] = path[i];
    }
    word[n++] = '"';
    if (end < length && edit[end] != ' ') {
        word[n++] = ' ';
    }
    word[n] = 0;
    return insert_text(word, sizeof(word));
}

static int edit_event(const struct window_packet *event) {
    if (event->operation == WINDOW_THEME) {
        changed = 0;
        warning_visible = 0;
        for (unsigned i = 0; i <= row; ++i) {
            if (line_color[i] == 0xff79e1c2U || line_color[i] == 0xff93e4ffU) {
                line_color[i] = MINT;
            }
        }
        window_fill(0, 0, TERMINAL_W, TERMINAL_H, BG);
        return 1;
    }
    if (event->operation == WINDOW_INPUT_LOST) {
        incoming.used = 0;
        dropped.token = 0;
        edit_key(27, 0);
    } else if (event->operation == WINDOW_DROP || event->operation == WINDOW_DROP_DATA) {
        const int result = drop_receive(&dropped, event);
        if (!result) {
            return 0;
        }
        rejected = rejected || result < 0 || fs_revision() != dropped.revision ||
            !drop_path(dropped.path.text);
    } else if (event->operation == WINDOW_COPY) {
        copy_edit(event);
        return 0;
    } else if (event->operation == WINDOW_PASTE) {
        const int result = transfer_append(&incoming, event);
        if (!result) {
            return 0;
        }
        rejected = rejected || result < 0 || !insert_text(incoming.text, sizeof(incoming.text));
    } else if (event->operation == WINDOW_KEY) {
        edit_key(event->key, (event->x & SCENE_KEY_MODIFIER_SHIFT) != 0);
    } else if (event->operation == WINDOW_INSERT) {
        rejected = rejected || !insert_text(event->text, sizeof(event->text));
    } else {
        return 0;
    }
    return 1;
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
static int edit_test(void) {
    const struct window_packet han = {.operation = WINDOW_INSERT, .text = "\xe4\xbd\xa0"};
    for (size_t i = 0; i < LINE_BYTES - 4U; ++i) {
        edit_key('a', 0);
    }
    if (!edit_event(&han) || rejected || line_bytes != LINE_BYTES - 1U) {
        return 0;
    }
    edit_key('x', 0);
    edit_key('\n', 0);
    if (!rejected || queued || history_size) {
        return 0;
    }
    edit_key(27, 0);
    for (size_t i = 0; i < LINE_BYTES - 3U; ++i) {
        edit_key('b', 0);
    }
    edit_event(&han);
    edit_key('\n', 0);
    if (!rejected || queued || history_size || line_bytes != LINE_BYTES - 3U) {
        return 0;
    }
    edit_event(&(struct window_packet){.operation = WINDOW_INPUT_LOST});
    edit_key('x', 0);
    edit_event(&(struct window_packet){.operation = WINDOW_INPUT_LOST});
    if (rejected || length || cursor || line_bytes || queued) {
        return 0;
    }
    edit_key('x', 0);
    edit_event(&han);
    edit_key(SCENE_SPECIAL_LEFT, 1);
    if (selected_bytes() != 3 || !insert_text("ab", 3) || cursor != anchor ||
        length != 3 || line_bytes != 3 || edit[0] != 'x' || edit[1] != 'a' || edit[2] != 'b') {
        return 0;
    }
    edit_key(1, 0);
    edit_key(SCENE_SPECIAL_DELETE, 0);
    if (length || line_bytes || cursor || anchor || !drop_path("/a b'c") ||
        line_bytes != 8 || edit[0] != '"' || edit[7] != '"' || queued) {
        return 0;
    }
    edit_key(27, 0);
    edit_key('"', 0);
    if (drop_path("/a") || length != 1) {
        return 0;
    }
    edit_key(27, 0);
    /* Splicing a joiner between two existing pictographs must leave the
     * caret at the new boundary, even before the next repaint. */
    edit_key(0x1f680, 0);
    edit_key(0x1f680, 0);
    edit_key(SCENE_SPECIAL_LEFT, 0);
    edit_key(0x200d, 0);
    if (cursor != 3 || anchor != cursor || line_bytes != 11) {
        return 0;
    }
    edit_key('\b', 0);
    if (line_bytes || cursor || length) {
        return 0;
    }
    edit_key('e', 0);
    for (unsigned i = 0; i < 128; ++i) {
        edit_key(0x301, 0);
    }
    edit_key(SCENE_SPECIAL_LEFT, 1);
    if (selected_bytes() != 257 || cluster_width(edit, length) != 1 || cursor) {
        return 0;
    }
    edit_key(SCENE_SPECIAL_DELETE, 0);
    if (line_bytes || length || cursor || anchor) {
        return 0;
    }
    for (unsigned i = 0; i < COLS - 2; ++i) {
        append('a');
    }
    append(0x1f680);
    append(0x200d);
    if (column != COLS || row) {
        return 0;
    }
    append(0x1f680);
    if (column != 4 || row != 1 || line_length[0] != COLS - 2U ||
        line_length[1] != 1 || lines[1][0].count != 3) {
        return 0;
    }
    row = column = 0;
    line_length[0] = 0;
    output_state = (struct grapheme){0};
    return 1;
}
#endif

static int start_shell(void) {
    int in[2], out[2];
    if (pipe(in) != 0 || pipe(out) != 0 || dup2(out[1], 2) != 2) {
        return -1;
    }
    const char *args[] = {"/bin/sh"};
    const int64_t child = spawn_io(1, args, in[0], out[1]);
    close(in[0]);
    close(out[1]);
    close(2);
    if (child < 0) {
        return -1;
    }
    input = in[1];
    output = out[0];
    shell = (uint64_t)child;
    return 0;
}

int main(void) {
    if (window_register(TERMINAL_W, TERMINAL_H,
            WINDOW_ACCEPT_TEXT | WINDOW_CLIPBOARD | WINDOW_DROP_TARGET | WINDOW_THEMED) < 0) {
        puts("Open Terminal from the taskbar.");
        return 1;
    }
    if (!cells_init()) {
        return 1;
    }
#if defined(SCENEOS_PROGRAM_SELF_TEST)
    if (!edit_test()) {
        return 4;
    }
    puts("Terminal rejected incomplete input: verified");
#endif
    if (start_shell() != 0) {
        return 1;
    }
    window_fill(0, 0, TERMINAL_W, TERMINAL_H, BG);
    banner("SceneOS  /  Shell", MINT);
    banner("Type help for commands. Try ls /bin", 0xffa7c3d2);
    newline();
    int dirty = 1;
    int closing = 0;
    for (;;) {
        struct window_packet event;
        int got = 0;
        if (queued == 0) {
            got = window_event(&event, dirty ? 0 : now_ns() + 12000000U);
        }
        if (got < 0) {
            return 2;
        }
        if (got != 0 && !closing) {
            if (event.operation == WINDOW_CLOSE ||
                (event.operation == WINDOW_KEY && event.key == 4)) {
                close(input);
                closing = 1;
            } else {
                dirty |= edit_event(&event);
            }
        }
        /* The terminal is the only input writer. A single write after POLL_WRITE
         * can be short. Drain output before retrying to avoid a pipe cycle. */
        if (queued != 0) {
            const int state = pollfd(input);
            if (state < 0 || (state & (int)SCENE_POLL_HUP) != 0) {
                queued = 0;
            } else if ((state & (int)SCENE_POLL_WRITE) != 0) {
                const int64_t n = write(input, command + sent, queued);
                if (n <= 0) {
                    queued = 0;
                } else {
                    queued -= (size_t)n;
                    sent += (size_t)n;
                }
            }
            if (queued != 0) {
                (void)scene_call(SCENE_SYS_YIELD, 0, 0, 0, 0);
            }
        }
        int flags = pollfd(output);
        for (int batch = 0; batch < 8 && (flags & (int)SCENE_POLL_READ) != 0; ++batch) {
            char bytes[512];
            const int64_t n = read(output, bytes, sizeof(bytes));
            if (n <= 0) {
                break;
            }
            for (int64_t i = 0; i < n; ++i) {
                uint32_t scalars[2];
                const size_t count = scene_utf8_feed(&decoder, (uint8_t)bytes[i], scalars);
                for (size_t j = 0; j < count; ++j) {
                    append(scalars[j]);
                }
            }
            dirty = 1;
            flags = pollfd(output);
        }
        if ((flags & (int)(SCENE_POLL_HUP | SCENE_POLL_READ)) == (int)SCENE_POLL_HUP) {
            uint32_t last[2];
            if (scene_utf8_finish(&decoder, last) != 0) {
                append(last[0]);
                paint();
            }
            struct scene_exit_status status;
            if (waitpid(shell, &status) == (int64_t)shell && status.fault == 0) {
                puts("Terminal reaped shell");
                return 0;
            }
            return 3;
        }
        if (dirty) {
            paint();
            dirty = 0;
        }
    }
}
