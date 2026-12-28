#include <scene.h>
#include <errno.h>
#include <string.h>

static int copy(int fd) {
    char bytes[1024];
    for (;;) {
        const int64_t n = read(fd, bytes, sizeof(bytes));
        if (n <= 0) {
            return n == 0 ? 0 : 1;
        }
        if (write_all(1, bytes, (size_t)n) != 0) {
            return 1;
        }
    }
}

int main(int argc, char **argv) {
    if (argc == 1) {
        return copy(0);
    }
    int result = 0;
    for (int i = 1; i < argc; ++i) {
        const int fd = open(argv[i], SCENE_O_RDONLY);
        if (fd < 0) {
            const char *reason = errno == SCENE_ENOENT ? "cat: no such file " :
                errno == SCENE_EISDIR ? "cat: is a directory " : "cat: cannot open ";
            (void)write_all(2, reason, strlen(reason));
            (void)write_all(2, argv[i], strlen(argv[i]));
            (void)write_all(2, "\n", 1);
            result = 1;
        } else {
            if (copy(fd) != 0) {
                result = 1;
            }
            close(fd);
        }
    }
    return result;
}
