#include <scene.h>
#include <string.h>

int main(int argc, char **argv) {
    /* Keep short lines together when other processes share the console.
     * Each argument fits with its separator under the process ABI. */
    char line[SCENE_ARG_LENGTH];
    size_t used = 0;
    for (int i = 1; i < argc; ++i) {
        const size_t length = strlen(argv[i]);
        if (length >= sizeof(line)) {
            return 1;
        }
        if (length >= sizeof(line) - used) {
            if (write_all(1, line, used) != 0) {
                return 1;
            }
            used = 0;
        }
        memcpy(line + used, argv[i], length);
        used += length;
        line[used++] = i + 1 < argc ? ' ' : '\n';
    }
    if (!used) {
        line[used++] = '\n';
    }
    return write_all(1, line, used) == 0 ? 0 : 1;
}
