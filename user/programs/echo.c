#include <scene.h>
#include <string.h>

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (i > 1 && write_all(1, " ", 1) != 0) {
            return 1;
        }
        const size_t length = strlen(argv[i]);
        if (write_all(1, argv[i], length) != 0) {
            return 1;
        }
    }
    return write_all(1, "\n", 1) == 0 ? 0 : 1;
}
