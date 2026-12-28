#include <window.h>
#include <cells.h>
#include <scene/utf8.h>

#define ROWS 17U
#define COLS 48U
#define BG 0xff102536U
#define TEXT 0xffe3edf0U
#define MINT 0xff79e1c2U
#define LINE_BYTES 4096U

/* Keep editing coordinates in Unicode scalars. Only IPC and pipes carry
 * UTF-8 bytes. A partial scalar from a pipe can span multiple reads. */
static uint32_t lines[ROWS][COLS + 1U];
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
    lines[row][0] = 0;
    line_length[row] = 0;
    line_color[row] = TEXT;
    column = 0;
}

static void append(uint32_t scalar) {
    if (scalar == '\n') {
        newline();
    } else if (scalar != '\r') {
        const uint32_t value = scalar >= 32 && scalar != 127 ? scalar : SCENE_UTF8_INVALID;
        const unsigned cells = cell_width(value);
        if (column + cells > COLS) {
            newline();
        }
        lines[row][line_length[row]++] = value;
        lines[row][line_length[row]] = 0;
        column += cells;
    }
}

static void banner(const char *text, uint32_t color) {
    line_color[row] = color;
    while (*text != 0) {
        append((uint8_t)*text++);
    }
    newline();
}

static void paint_text(unsigned col, unsigned line, const uint32_t *scalars, size_t count,
        uint32_t color) {
    while (count > 0 && *scalars != 0) {
        struct window_packet packet = {
            .operation = WINDOW_TEXT, .x = 18U + col * 12U,
            .y = 14U + line * 20U, .width = 2, .color = color
        };
        size_t offset = 0;
        while (count > 0 && *scalars != 0) {
            size_t n = scene_text_input_encode_utf8(*scalars, (uint8_t *)packet.text + offset,
                sizeof(packet.text) - 1U - offset);
            if (n == 0) {
                break;
            }
            offset += n;
            col += cell_width(*scalars);
            ++scalars;
            --count;
        }
        if (offset == 0) {
            return;
        }
        window_send(&packet);
    }
}

static void paint(void) {
    const unsigned top = 14U + changed * 20U;
    window_fill(0, top, TERMINAL_W, (row - changed + 1U) * 20U, BG);
    for (unsigned i = changed; i <= row; ++i) {
        paint_text(0, i, lines[i], COLS, line_color[i]);
    }
    const unsigned available = COLS - column;
    size_t start = cursor;
    unsigned left = 0;
    while (start > 0 && left + cell_width(edit[start - 1U]) < available) {
        left += cell_width(edit[--start]);
    }
    size_t visible = cursor - start;
    unsigned cells = left;
    while (start + visible < length && cells + cell_width(edit[start + visible]) <= available) {
        cells += cell_width(edit[start + visible++]);
    }
    paint_text(column, row, edit + start, visible, MINT);
    window_fill(18U + (column + left) * 12U,
        29U + row * 20U, 10, 2, MINT);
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

static void edit_key(uint32_t key) {
    if (rejected && key != 27 && key != 3) {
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
    } else if ((key == '\b' && cursor != 0) ||
               (key == SCENE_SPECIAL_DELETE && cursor < length)) {
        if (key == '\b') {
            --cursor;
        }
        line_bytes -= encoded_size(edit[cursor]);
        --length;
        memmove(edit + cursor, edit + cursor + 1U, (length - cursor) * sizeof(*edit));
    } else if (key == SCENE_SPECIAL_LEFT && cursor != 0) {
        --cursor;
    } else if (key == SCENE_SPECIAL_RIGHT && cursor < length) {
        ++cursor;
    } else if (key == SCENE_SPECIAL_UP) {
        cursor = length = history_size;
        line_bytes = history_bytes;
        memcpy(edit, history, length * sizeof(*edit));
    } else if (key == SCENE_SPECIAL_HOME) {
        cursor = 0;
    } else if (key == SCENE_SPECIAL_END) {
        cursor = length;
    } else if (key == 3 || key == 27 || key == SCENE_SPECIAL_DOWN) {
        length = cursor = line_bytes = 0;
        rejected = 0;
    } else if (key >= 32 && key != 127) {
        const size_t size = encoded_size(key);
        if (size == 0) {
            return;
        }
        if (line_bytes + size >= sizeof(command)) {
            rejected = 1;
            return;
        }
        memmove(edit + cursor + 1U, edit + cursor, (length - cursor) * sizeof(*edit));
        edit[cursor++] = key;
        ++length;
        line_bytes += size;
    }
}

/* Reject the whole commit on invalid UTF-8, control characters or a full
 * line. An IME cannot synthesize Enter or a terminal editing action. */
static int insert_text(const struct window_packet *packet) {
    struct scene_utf8_stream stream = {0};
    uint32_t scalars[sizeof(packet->text)];
    size_t count = 0;
    size_t bytes = 0;
    while (bytes < sizeof(packet->text) && packet->text[bytes]) {
        uint32_t decoded[2];
        const size_t n = scene_utf8_feed(&stream, (uint8_t)packet->text[bytes++], decoded);
        if (n != 0) {
            if (n != 1U || decoded[0] == SCENE_UTF8_INVALID || decoded[0] < 32U ||
                (decoded[0] >= 127U && decoded[0] < 160U)) {
                return 0;
            }
            scalars[count++] = decoded[0];
        }
    }
    if (!count || bytes == sizeof(packet->text) || stream.remaining ||
        bytes + line_bytes >= sizeof(command)) {
        return 0;
    }
    memmove(edit + cursor + count, edit + cursor, (length - cursor) * sizeof(*edit));
    memcpy(edit + cursor, scalars, count * sizeof(*edit));
    length += count;
    cursor += count;
    line_bytes += bytes;
    return 1;
}

static int edit_event(const struct window_packet *event) {
    if (event->operation == WINDOW_INPUT_LOST) {
        edit_key(27);
    } else if (event->operation == WINDOW_KEY) {
        edit_key(event->key);
    } else if (event->operation == WINDOW_INSERT) {
        rejected = rejected || !insert_text(event);
    } else {
        return 0;
    }
    return 1;
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
static int edit_test(void) {
    const struct window_packet han = {.operation = WINDOW_INSERT, .text = "\xe4\xbd\xa0"};
    for (size_t i = 0; i < LINE_BYTES - 4U; ++i) {
        edit_key('a');
    }
    if (!edit_event(&han) || rejected || line_bytes != LINE_BYTES - 1U) {
        return 0;
    }
    edit_key('x');
    edit_key('\n');
    if (!rejected || queued || history_size) {
        return 0;
    }
    edit_key(27);
    for (size_t i = 0; i < LINE_BYTES - 3U; ++i) {
        edit_key('b');
    }
    edit_event(&han);
    edit_key('\n');
    if (!rejected || queued || history_size || line_bytes != LINE_BYTES - 3U) {
        return 0;
    }
    edit_event(&(struct window_packet){.operation = WINDOW_INPUT_LOST});
    edit_key('x');
    edit_event(&(struct window_packet){.operation = WINDOW_INPUT_LOST});
    return !rejected && !length && !cursor && !line_bytes && !queued;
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
    if (window_register(TERMINAL_W, TERMINAL_H, WINDOW_ACCEPT_TEXT) < 0) {
        puts("Open Terminal from the taskbar.");
        return 1;
    }
#if defined(SCENEOS_PROGRAM_SELF_TEST)
    if (!edit_test()) {
        return 4;
    }
    puts("Terminal rejected incomplete input: verified");
#endif
    if (!cells_init() || start_shell() != 0) {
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
            if (column == COLS) {
                newline();
            }
            dirty = 1;
            flags = pollfd(output);
        }
        if ((flags & (int)(SCENE_POLL_HUP | SCENE_POLL_READ)) == (int)SCENE_POLL_HUP) {
            uint32_t last[2];
            if (scene_utf8_finish(&decoder, last) != 0) {
                append(last[0]);
                if (column == COLS) {
                    newline();
                }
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
