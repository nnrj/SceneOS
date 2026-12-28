#include <window.h>

#define ROWS 17U
#define COLS 48U
#define BG 0xff102536U
#define TEXT 0xffe3edf0U
#define MINT 0xff79e1c2U

static char lines[ROWS][COLS + 1U];
static uint32_t line_color[ROWS];
static unsigned row;
static unsigned column;
static unsigned changed;
static char edit[256];
static char history[256];
static size_t length;
static size_t cursor;
static size_t queued;
static size_t sent;
static int input;
static int output;
static uint64_t shell;

static void newline(void) {
    if (row + 1U == ROWS) {
        memmove(lines, lines + 1, sizeof(lines) - sizeof(lines[0]));
        memmove(line_color, line_color + 1, sizeof(line_color) - sizeof(line_color[0]));
        changed = 0;
    } else {
        ++row;
    }
    lines[row][0] = 0;
    line_color[row] = TEXT;
    column = 0;
}

static void append(char c) {
    if (c == '\n') {
        newline();
    } else if (c != '\r') {
        if (column == COLS) {
            newline();
        }
        lines[row][column++] = c >= ' ' && c <= '~' ? c : '?';
        lines[row][column] = 0;
    }
}

static void banner(const char *text, uint32_t color) {
    line_color[row] = color;
    while (*text != 0) {
        append(*text++);
    }
    newline();
}

static void paint(void) {
    const unsigned top = 14U + changed * 20U;
    window_fill(0, top, TERMINAL_W, (row - changed + 1U) * 20U, BG);
    for (unsigned i = changed; i <= row; ++i) {
        if (lines[i][0] != 0) {
            window_text(18, 14U + i * 20U, lines[i], 2, line_color[i]);
        }
    }
    const unsigned available = COLS - column;
    const size_t start = cursor >= available ? cursor - available + 1U : 0;
    char visible[COLS + 1U];
    size_t n = 0;
    while (n < available && start + n < length) {
        visible[n] = edit[start + n];
        ++n;
    }
    visible[n] = 0;
    if (n > 0) {
        window_text(18U + column * 12U, 14U + row * 20U, visible, 2, MINT);
    }
    window_fill(18U + (column + (uint32_t)(cursor - start)) * 12U,
        29U + row * 20U, 10, 2, MINT);
    window_control(WINDOW_COMMIT);
    changed = row;
}

static void edit_key(uint32_t key) {
    if (key == '\n') {
        if (length != 0) {
            memcpy(history, edit, length);
            history[length] = 0;
        }
        for (size_t i = 0; i < length; ++i) {
            append(edit[i]);
        }
        newline();
        edit[length++] = '\n';
        queued = length;
        sent = 0;
        length = cursor = 0;
    } else if (key == '\b' && cursor != 0) {
        --cursor;
        --length;
        memmove(edit + cursor, edit + cursor + 1U, length - cursor);
    } else if (key == SCENE_SPECIAL_DELETE && cursor < length) {
        --length;
        memmove(edit + cursor, edit + cursor + 1U, length - cursor);
    } else if (key == SCENE_SPECIAL_LEFT && cursor != 0) {
        --cursor;
    } else if (key == SCENE_SPECIAL_RIGHT && cursor < length) {
        ++cursor;
    } else if (key == SCENE_SPECIAL_UP) {
        cursor = length = strlen(history);
        memcpy(edit, history, length);
    } else if (key == SCENE_SPECIAL_HOME) {
        cursor = 0;
    } else if (key == SCENE_SPECIAL_END) {
        cursor = length;
    } else if (key == 3 || key == 27 || key == SCENE_SPECIAL_DOWN) {
        cursor = length = 0;
    } else if (key >= 32 && key < 127 && length < sizeof(edit) - 1U) {
        memmove(edit + cursor + 1U, edit + cursor, length - cursor);
        edit[cursor++] = (char)key;
        ++length;
    }
}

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
    if (scene_call(SCENE_SYS_WINDOW_PARENT, 0, 0, 0, 0) < 0) {
        puts("Open Terminal from the taskbar.");
        return 1;
    }
    if (start_shell() != 0) {
        return 1;
    }
    window_control(WINDOW_OPEN);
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
            } else if (event.operation == WINDOW_KEY) {
                edit_key(event.key);
                dirty = 1;
            }
        }
        /* The terminal is the only input writer. A single write after POLL_WRITE
         * can be short. Drain output before retrying to avoid a pipe cycle. */
        if (queued != 0) {
            const int state = pollfd(input);
            if (state < 0 || (state & (int)SCENE_POLL_HUP) != 0) {
                queued = 0;
            } else if ((state & (int)SCENE_POLL_WRITE) != 0) {
                const int64_t n = write(input, edit + sent, queued);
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
                append(bytes[i]);
            }
            if (column == COLS) {
                newline();
            }
            dirty = 1;
            flags = pollfd(output);
        }
        if ((flags & (int)(SCENE_POLL_HUP | SCENE_POLL_READ)) == (int)SCENE_POLL_HUP) {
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
