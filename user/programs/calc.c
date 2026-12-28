#include <scene.h>
#include <string.h>

#include <arithmetic.h>

int main(int argc, char **argv) {
    char input[SCENE_ARG_MAX * SCENE_ARG_LENGTH];
    size_t size = 0;
    for (int i = 1; i < argc; ++i) {
        const size_t n = strlen(argv[i]);
        if (size + n + 1U >= sizeof(input)) {
            return 2;
        }
        input[size++] = ' ';
        memcpy(input + size, argv[i], n);
        size += n;
    }
    input[size] = 0;
    char result[RESULT_CAP];
    if (!calculate(input, result)) {
        static const char error[] = "calc  invalid expression, division by zero or out of range\n";
        (void)write_all(2, error, sizeof(error) - 1U);
        return 2;
    }
    return puts(result) == 0 ? 0 : 1;
}
