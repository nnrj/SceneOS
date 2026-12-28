#include <scene.h>

int main(void) {
    char bytes[512];
    for (;;) {
        const int64_t n = read(0, bytes, sizeof(bytes));
        if (n <= 0) {
            return n == 0 ? 0 : 1;
        }
        for (int64_t i = 0; i < n; ++i) {
            if (bytes[i] >= 'a' && bytes[i] <= 'z') {
                bytes[i] = (char)(bytes[i] - 'a' + 'A');
            }
        }
        if (write_all(1, bytes, (size_t)n) != 0) {
            return 1;
        }
    }
}
