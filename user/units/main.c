#include <scene.h>
#include "units.h"

int main(int argc, char **argv) {
    if (argc == 4) {
#if UNIT_VERSION == 1
        char result[RESULT_CAP];
        if (scale_units(argv[1], argv[2], argv[3], result)) {
            return puts(result) ? 1 : 0;
        }
#else
        struct conversion request = {argv[1], argv[2], argv[3], {0}};
        if (convert_units(&request)) {
            return puts(request.result) ? 1 : 0;
        }
#endif
    }
    static const char help[] = "pkg run units VALUE FROM TO    m km mi ft | kg lb"
#if UNIT_VERSION == 2
        " | c f k"
#endif
        "\n";
    (void)write_all(2, help, sizeof(help) - 1);
    return 2;
}
