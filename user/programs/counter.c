#include <clipboard.h>

static struct transfer incoming;

static const char *decimal(unsigned value, char digits[5]) {
    unsigned i = 4;
    digits[i] = 0;
    do {
        digits[--i] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0);
    return digits + i;
}

static void paint(unsigned value, int error) {
    char digits[5];
    const char *number = decimal(value, digits);
    window_fill(0, 0, COUNTER_W, COUNTER_H, style(0xfff8f3e9, 0xff16263a));
    if (error) {
        window_text(42, 20, "Use 1-4 digits", 2, style(0xffb64428, 0xffffa985));
    } else {
        window_text(90, 20, "CLICKS", 2, style(0xff466071, 0xffbbd4e5));
    }
    window_text(132U - (uint32_t)strlen(number) * 18U, 53, number, 6, style(0xff162f45, 0xfff2f9ff));
    window_fill(22, 124, 94, 48, style(0xffdee4df, 0xff32475f));
    window_fill(126, 124, 116, 48, 0xffb64428);
    window_text(40, 141, "Reset", 2, style(0xff213c50, 0xfff2f9ff));
    window_text(160, 141, "+ 1", 2, 0xffffffff);
    window_control(WINDOW_COMMIT);
}

int main(void) {
    if (window_register(COUNTER_W, COUNTER_H, WINDOW_CLIPBOARD | WINDOW_THEMED) < 0) {
        puts("Open Counter from the taskbar.");
        return 1;
    }
    unsigned count = 0;
    paint(count, 0);
    for (;;) {
        struct window_packet event;
        const int got = window_event(&event, now_ns() + 1000000000U);
        if (got < 0) {
            return 2;
        }
        if (got == 0) {
            continue;
        }
        if (event.operation == WINDOW_CLOSE) {
            return 0;
        }
        if (event.operation == WINDOW_THEME) {
            paint(count, 0);
            continue;
        }
        if (event.operation == WINDOW_COPY) {
            char digits[5];
            clipboard_reply(&event, decimal(count, digits));
            continue;
        } else if (event.operation == WINDOW_PASTE) {
            const int result = transfer_append(&incoming, &event);
            if (!result) {
                continue;
            }
            int error = result < 0 || incoming.total > 4;
            unsigned value = 0;
            for (uint32_t i = 0; !error && i < incoming.total; ++i) {
                const unsigned ch = (uint8_t)incoming.text[i];
                error = ch < '0' || ch > '9';
                value = value * 10U + ch - '0';
            }
            if (!error) {
                count = value;
            }
            paint(count, error);
            continue;
        } else if (event.operation == WINDOW_CLICK && event.y >= 124 && event.y < 172) {
            if (event.x >= 126 && event.x < 242) {
                count = (count + 1U) % 10000U;
            } else if (event.x >= 22 && event.x < 116) {
                count = 0;
            } else {
                continue;
            }
        } else if (event.operation == WINDOW_POINTER) {
            const uint32_t pressed = event.pointer.changed & event.pointer.buttons;
            const int64_t step = (int64_t)event.pointer.wheel + event.pointer.horizontal +
                ((pressed & SCENE_BUTTON_EXTRA) != 0) - ((pressed & SCENE_BUTTON_SIDE) != 0);
            if (step == 0) {
                continue;
            }
            count = (unsigned)((count + step % 10000 + 10000) % 10000);
        } else if (event.operation == WINDOW_KEY && (event.key == ' ' || event.key == '\n')) {
            count = (count + 1U) % 10000U;
        } else {
            continue;
        }
        paint(count, 0);
    }
}
