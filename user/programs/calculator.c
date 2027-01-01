#include <arithmetic.h>
#include <clipboard.h>
#include <scene/keys.h>

#define WIDTH 300U
#define HEIGHT 360U
#define PAPER style(0xffedf2f5U, 0xff16263aU)
#define INK style(0xff152e40U, 0xfff2f9ffU)

static const char keys[] = "C()/789*456-123+0.<=";
static int selected = -1;
static char input[96];
static char previous[sizeof(input)];
static size_t used;
static int evaluated;
static int error;
static struct transfer incoming;

static void paint(int all) {
    if (all) {
        window_fill(0, 0, WIDTH, HEIGHT, PAPER);
        for (unsigned i = 0; i < sizeof(keys) - 1U; ++i) {
            const unsigned x = 14U + (i % 4U) * 69U;
            const unsigned y = 92U + (i / 4U) * 52U;
            const char caption[] = {keys[i], 0};
            const int op = i % 4U == 3U || i < 4U;
            const uint32_t bg = keys[i] == '=' ? 0xff176b70U :
                keys[i] == 'C' ? style(0xffffded0U, 0xff6a3840) :
                op ? style(0xffd3e3ebU, 0xff38536d) : style(0xffffffffU, 0xff22384f);
            window_fill(x, y, 64, 46, bg);
            if (selected == (int)i) {
                window_fill(x + 6, y + 40, 52, 3,
                    keys[i] == '=' ? 0xffffffffU : style(0xff136a68, 0xff7fe5c4));
            }
            window_text(x + 25, y + 12, caption, 3, keys[i] == '=' ? 0xffffffffU : INK);
        }
    }
    window_fill(0, 0, WIDTH, 90, PAPER);
    const char *hint = error == 2 ? "Paste rejected" :
        error ? "Check expression" : used == sizeof(input) - 1U ?
        "Input full" : previous;
    const size_t n = strlen(hint);
    if (n) {
        window_text(15, 14, hint + (n > 22U ? n - 22U : 0U), 2,
            error ? style(0xffb64428U, 0xffffa985) : style(0xff426476U, 0xffbbd4e5));
    }
    const uint32_t scale = used > 15U ? 2U : 3U;
    const size_t len = used == 0 ? 1U : used > 22U ? 22U : used;
    window_text(WIDTH - 14U - (uint32_t)len * 6U * scale, 46,
        used ? input + used - len : "0", scale, INK);
    window_control(WINDOW_COMMIT);
}

static int enter(uint32_t key) {
    if (key == '=' || key == '\n') {
        char result[RESULT_CAP];
        if (used && !evaluated) {
            error = !calculate(input, result);
            if (!error) {
                memcpy(previous, input, used + 1U);
                used = strlen(result);
                memcpy(input, result, used + 1U);
                evaluated = 1;
            }
        }
        return 1;
    }
    if (key == 27 || key == 'C' || key == 'c') {
        used = 0;
        previous[0] = 0;
    } else if (key == '\b' || key == '<') {
        if (used) {
            --used;
        }
    } else {
        const int op = key == '+' || key == '-' || key == '*' || key == '/';
        if (!op && key != '(' && key != ')' && key != '.' && (key < '0' || key > '9')) {
            return 0;
        }
        if (evaluated && !op) {
            used = 0;
        }
        if (used < sizeof(input) - 1U) {
            input[used++] = (char)key;
        }
    }
    error = evaluated = 0;
    input[used] = 0;
    return 1;
}

static int paste(void) {
    if (incoming.total >= sizeof(input)) {
        return 0;
    }
    for (size_t i = 0; i < incoming.total; ++i) {
        const char c = incoming.text[i];
        if ((c < '0' || c > '9') && c != '.' && c != '*' && c != '/' &&
                c != '+' && c != '-' && c != '(' && c != ')' && c != ' ') {
            return 0;
        }
    }
    used = incoming.total;
    memcpy(input, incoming.text, used + 1U);
    previous[0] = 0;
    evaluated = 0;
    return 1;
}

int main(void) {
    if (window_register(WIDTH, HEIGHT, WINDOW_CLIPBOARD | WINDOW_THEMED) < 0) {
        puts("Open Calculator from Start.");
        return 1;
    }
    paint(1);
    for (;;) {
        struct window_packet event;
        const int got = window_event(&event, now_ns() + 1000000000U);
        if (got < 0) {
            return 2;
        }
        if (!got) {
            continue;
        }
        if (event.operation == WINDOW_CLOSE) {
            return 0;
        }
        uint32_t key = 0;
        if (event.operation == WINDOW_THEME) {
            paint(1);
        } else if (event.operation == WINDOW_COPY) {
            clipboard_reply(&event, used ? input : "0");
        } else if (event.operation == WINDOW_PASTE) {
            const int result = transfer_append(&incoming, &event);
            if (result) {
                error = result > 0 && paste() ? 0 : 2;
                paint(0);
            }
        } else if (event.operation == WINDOW_INPUT_LOST) {
            key = 27;
        } else if (event.operation == WINDOW_KEY) {
            key = event.key;
            if (key == '\t') {
                const int n = (int)sizeof(keys) - 1;
                const int back = (event.x & SCENE_KEY_MODIFIER_SHIFT) != 0;
                if (selected < 0 && back) {
                    selected = 0;
                }
                selected = (selected + (back ? n - 1 : 1)) % n;
                paint(1);
                continue;
            }
            if (key == ' ' && selected >= 0) {
                key = (uint8_t)keys[selected];
            }
        } else if (event.operation == WINDOW_CLICK && event.x >= 14U && event.y >= 92U) {
            const uint32_t x = event.x - 14U;
            const uint32_t y = event.y - 92U;
            if (x < 276U && y < 260U && x % 69U < 64U && y % 52U < 46U) {
                selected = (int)(y / 52U * 4U + x / 69U);
                key = (uint8_t)keys[selected];
            }
        }
        if (key && enter(key)) {
            paint(event.operation == WINDOW_CLICK);
        }
    }
}
