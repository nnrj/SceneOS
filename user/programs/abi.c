#include <scene.h>

static int number(unsigned value) {
    char digits[10];
    size_t n = sizeof(digits);
    do {
        digits[--n] = (char)('0' + value % 10U);
        value /= 10U;
    } while (value);
    return write_all(1, digits + n, sizeof(digits) - n);
}

int main(int argc, char **argv) {
    struct scene_abi_info info;
    if (scene_abi_query(&info) != sizeof(info)) {
        return 1;
    }
    if (argc == 1) {
        unsigned count = 0;
        for (unsigned i = 1; i < 128; ++i) {
            count += (unsigned)((info.calls[i / 64] >> (i % 64)) & 1U);
        }
        return write_all(1, "SceneOS ABI ", 12) || number(info.major) || write_all(1, ".", 1) ||
            number(info.minor) || write_all(1, "  machine ", 10) || number(info.machine) ||
            write_all(1, "  page ", 7) || number(info.page_size) ||
            write_all(1, "  calls ", 8) || number(count) || puts("");
    }
    if (argc == 2 && argv[1][0]) {
        unsigned index = 0;
        for (const char *s = argv[1]; *s; ++s) {
            if (*s < '0' || *s > '9') {
                return 2;
            }
            index = index * 10 + (unsigned)(*s - '0');
            if (index >= 128) {
                return 2;
            }
        }
        if (info.calls[index / 64] & (UINT64_C(1) << (index % 64))) {
            return puts("implemented");
        }
        puts("absent");
        return 1;
    }
    puts("abi [call-number]");
    return 2;
}
