#include <scene.h>

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : ".";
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
        if (puts(name) != 0) {
            return 1;
        }
    }
}
