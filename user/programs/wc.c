#include <scene.h>
#include <string.h>

static int number(uint64_t value) {
    char digits[20];
    size_t i = sizeof(digits);
    do {
        digits[--i] = (char)('0' + value % 10U);
        value /= 10U;
    } while (value != 0);
    return write_all(1, digits + i, sizeof(digits) - i);
}

int main(int argc, char **argv) {
    const int count_only = argc == 2 && strcmp(argv[1], "-c") == 0;
    if (argc > 1 && !count_only) {
        puts("usage: wc [-c] < file");
        return 1;
    }
    uint64_t lines = 0;
    uint64_t words = 0;
    uint64_t bytes = 0;
    int in_word = 0;
    char data[512];
    for (;;) {
        const int64_t n = read(0, data, sizeof(data));
        if (n < 0) {
            return 1;
        }
        if (n == 0) {
            break;
        }
        bytes += (uint64_t)n;
        for (int64_t i = 0; i < n; ++i) {
            if (data[i] == '\n') {
                ++lines;
            }
            if (data[i] == ' ' || (data[i] >= '\t' && data[i] <= '\r')) {
                in_word = 0;
            } else if (!in_word) {
                ++words;
                in_word = 1;
            }
        }
    }
    if (!count_only && (number(lines) || write_all(1, " ", 1) ||
        number(words) || write_all(1, " ", 1))) {
        return 1;
    }
    return number(bytes) || write_all(1, "\n", 1);
}
