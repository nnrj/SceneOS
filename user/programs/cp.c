#include <transfer_tool.h>
#include <errno.h>

/* Staging lives at a fixed, non-movable parent so a long destination
 * path or concurrent folder move can't strand a cleanup operation. */
static int copy_file(const char *source, const char *target) {
    struct scene_stat info;
    const int status = stat(target, &info);
    if (status != -SCENE_ENOENT) {
        return status == 0 ? -SCENE_EEXIST : status;
    }
    const int input = open(source, SCENE_O_RDONLY);
    if (input < 0) {
        return input;
    }
    char temporary[] = "/data/C0000000.TMP";
    const char *leaf = target;
    for (const char *p = target; *p; ++p) {
        if (*p == '/') {
            leaf = p + 1;
        }
    }
    if (*leaf == 'C' || *leaf == 'c') {
        temporary[6] = 'T';
    }
    int output = -SCENE_EEXIST;
    for (uint32_t i = 0; i < 256 && output == -SCENE_EEXIST; ++i) {
        uint32_t value = (uint32_t)getpid() * 256U + i;
        for (size_t j = 0; j < 7; ++j) {
            temporary[13 - j] = "0123456789ABCDEF"[value & 15U];
            value >>= 4U;
        }
        output = open(temporary, SCENE_O_WRONLY | SCENE_O_CREAT | SCENE_O_EXCL | SCENE_O_PRIVATE);
    }
    if (output < 0) {
        (void)close(input);
        return output;
    }
    uint8_t bytes[4096];
    int error;
    for (;;) {
        const int64_t n = read(input, bytes, sizeof(bytes));
        if (n <= 0) {
            error = n < 0 ? (int)n : publish(output, target);
            break;
        }
        if (write_all(output, bytes, (size_t)n) != 0) {
            error = errno ? -errno : -SCENE_EIO;
            break;
        }
    }
    (void)close(input);
    if (error != 0 && publish(output, 0) != 0) {
        path_error("cp", temporary, -SCENE_EIO);
        (void)close(output);
    }
    return error;
}

int main(int argc, char **argv) {
    return transfer_tool(argc, argv, "cp", copy_file);
}
