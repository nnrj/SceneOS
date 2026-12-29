#include "../loader/package.h"

int main(int argc, char **argv) {
    if (!argc) {
        return 126;
    }
    link_image(argv[0], 0, false);
    return invoke_program(argc, argv);
}
