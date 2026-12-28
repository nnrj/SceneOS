#ifndef SCENE_PATH_TOOL_H
#define SCENE_PATH_TOOL_H

#include <scene.h>
#include <string.h>

/* Report each failure on stderr and continue with the other operands. */
static int path_tool(int argc, char **argv, const char *tool, int (*operation)(const char *)) {
    int result = 0;
    if (argc < 2) {
        (void)write_all(2, tool, strlen(tool));
        (void)write_all(2, "  missing path\n", 15);
        return 2;
    }
    for (int i = 1; i < argc; ++i) {
        const int error = operation(argv[i]);
        if (error == 0) {
            continue;
        }
        const char *reason;
        switch (-error) {
            case SCENE_EEXIST: reason = "already exists"; break;
            case SCENE_ENOENT: reason = "no such file or directory"; break;
            case SCENE_EISDIR: reason = "is a directory"; break;
            case SCENE_ENOTDIR: reason = "not a directory"; break;
            case SCENE_ENOTEMPTY: reason = "directory not empty"; break;
            case SCENE_EBUSY: reason = "in use"; break;
            case SCENE_EROFS: reason = "read only"; break;
            case SCENE_EINVAL: reason = "invalid name"; break;
            case SCENE_ENAMETOOLONG: reason = "path too long"; break;
            case SCENE_ENOSPC: reason = "disk full"; break;
            default: reason = "operation failed"; break;
        }
        (void)write_all(2, tool, strlen(tool));
        (void)write_all(2, "  ", 2);
        (void)write_all(2, argv[i], strlen(argv[i]));
        (void)write_all(2, "  ", 2);
        (void)write_all(2, reason, strlen(reason));
        (void)write_all(2, "\n", 1);
        result = 1;
    }
    return result;
}
#endif
