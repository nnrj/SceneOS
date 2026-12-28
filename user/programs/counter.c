#include <window.h>

static void paint(unsigned value) {
    char digits[5];
    unsigned i = 4;
    digits[i] = 0;
    do {
        digits[--i] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0);
    window_fill(0, 0, COUNTER_W, COUNTER_H, 0xfff8f3e9);
    window_text(90, 20, "CLICKS", 2, 0xff466071);
    window_text(132U - (4U - i) * 18U, 53, digits + i, 6, 0xff162f45);
    window_fill(22, 124, 94, 48, 0xffdee4df);
    window_fill(126, 124, 116, 48, 0xffb64428);
    window_text(40, 141, "Reset", 2, 0xff213c50);
    window_text(160, 141, "+ 1", 2, 0xffffffff);
    window_control(WINDOW_COMMIT);
}

int main(void) {
    if (scene_call(SCENE_SYS_WINDOW_PARENT, 0, 0, 0, 0) < 0) {
        puts("Open Counter from the taskbar.");
        return 1;
    }
    window_control(WINDOW_OPEN);
    unsigned count = 0;
    paint(count);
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
        if (event.operation == WINDOW_CLICK && event.y >= 124 && event.y < 172) {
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
        paint(count);
    }
}
