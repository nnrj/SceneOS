#ifndef SCENE_TRANSFER_TOOL_H
#define SCENE_TRANSFER_TOOL_H

#include <path_tool.h>

static int transfer_tool(int argc, char **argv, const char *tool,
        int (*operation)(const char *, const char *)) {
    if (argc < 3) {
        static const char usage[] = "  expected source and destination\n";
        (void)write_all(2, tool, strlen(tool));
        (void)write_all(2, usage, sizeof(usage) - 1U);
        return 2;
    }
    const char *dest = argv[argc - 1];
    struct scene_stat info;
    const int status = stat(dest, &info);
    const int directory = status == 0 && info.type == SCENE_FILE_DIRECTORY;
    if ((status != 0 && status != -SCENE_ENOENT) || (argc > 3 && !directory)) {
        path_error(tool, dest, status != 0 ? status : -SCENE_ENOTDIR);
        return 1;
    }
    int result = 0;
    for (int i = 1; i < argc - 1; ++i) {
        char joined[SCENE_PATH_CAP];
        const char *source = argv[i];
        const char *target = dest;
        if (directory) {
            size_t end = strlen(source);
            while (end > 0 && source[end - 1] == '/') {
                --end;
            }
            size_t start = end;
            while (start > 0 && source[start - 1] != '/') {
                --start;
            }
            const size_t length = end - start;
            const size_t n = strlen(dest);
            const size_t slash = n > 0 && dest[n - 1] != '/' ? 1U : 0U;
            if (length == 0 || n + slash + length >= sizeof(joined)) {
                path_error(tool, source, length == 0 ? -SCENE_EINVAL : -SCENE_ENAMETOOLONG);
                result = 1;
                continue;
            }
            memcpy(joined, dest, n);
            if (slash) {
                joined[n] = '/';
            }
            memcpy(joined + n + slash, source + start, length);
            joined[n + slash + length] = 0;
            target = joined;
        }
        const int error = operation(source, target);
        if (error != 0) {
            path_error(tool, error == -SCENE_EEXIST ? target : source, error);
            result = 1;
        }
    }
    return result;
}

#endif
