#include <scene.h>
#include <string.h>

int main(int argc, char **argv) {
    const int mark = argc > 1 && strcmp(argv[1], "-p") == 0;
    const char *path = argc > 1 + mark ? argv[1 + mark] : ".";
    const size_t length = strlen(path);
    if (argc > 2 + mark || length == 0 || length >= SCENE_NAME_MAX) {
        puts("usage  ls [-p] [directory]");
        return 2;
    }
    char name[SCENE_NAME_MAX];
    for (size_t i = 0;; ++i) {
        const int result = listdir(path, i, name);
        if (result < 0) {
            puts("ls: cannot list directory");
            return 1;
        }
        if (result == 0) {
            return 0;
        }
        int folder = 0;
        if (mark) {
            char full[SCENE_NAME_MAX];
            struct scene_stat info;
            size_t n = length;
            memcpy(full, path, n);
            if (full[n - 1U] != '/') {
                full[n++] = '/';
            }
            if (n + strlen(name) >= sizeof(full)) {
                return 1;
            }
            memcpy(full + n, name, strlen(name) + 1U);
            if (stat(full, &info) != 0) {
                return 1;
            }
            folder = info.type == SCENE_FILE_DIRECTORY;
        }
        if (write_all(1, name, strlen(name)) != 0 || puts(folder ? "/" : "") != 0) {
            return 1;
        }
    }
}
