#include <scene.h>
#include <string.h>

static uint8_t expected[1301];
static uint8_t actual[1301];

static int round_trip(void) {
    for (size_t i = 0; i < sizeof(expected); ++i) {
        expected[i] = (uint8_t)(i * 37U + 9U);
    }
    int fd = open("round.txt", SCENE_O_RDONLY);
    if (fd == -SCENE_ENOENT) {
        fd = open("round.txt", SCENE_O_CREAT | SCENE_O_RDWR);
        if (fd != 3 || write(fd, expected, 1025) != 1025 ||
            lseek(fd, -515, SCENE_SEEK_END) != 510 ||
            write(fd, "bad!", 4) != 4 || lseek(fd, 510, SCENE_SEEK_SET) != 510 ||
            write(fd, expected + 510, 4) != 4 || close(fd) != 0) {
            return 10;
        }
        fd = open("ROUND.TXT", SCENE_O_WRONLY | SCENE_O_APPEND);
        if (fd != 3 || write(fd, expected + 1025, 276) != 276 || close(fd) != 0) {
            return 11;
        }
        puts("FAT32 file created across three clusters");
        fd = open("round.txt", SCENE_O_RDONLY);
    } else {
        puts("Found FAT32 file after reboot");
    }
    if (fd != 3 || dup2(fd, 7) != 7 || write(fd, actual, 1) != -SCENE_EBADF ||
        read(fd, (void *)UINTPTR_MAX, 10) != -SCENE_EFAULT ||
        read(7, actual, 517) != 517 || close(7) != 0 ||
        read(fd, actual + 517, sizeof(actual) - 517) != 784 ||
        memcmp(actual, expected, sizeof(actual)) != 0 || read(fd, actual, 1) != 0 ||
        lseek(fd, -1302, SCENE_SEEK_END) != -SCENE_EINVAL || close(fd) != 0 ||
        close(fd) != -SCENE_EBADF) {
        return 12;
    }
    puts("FAT32 data, shared offsets and checked reads verified");
    return 0;
}

int main(int argc, char **argv) {
    char name[SCENE_NAME_MAX];
    if (argc == 2 && strcmp(argv[1], "inherit") == 0) {
        return getcwd(name, sizeof(name)) == 5 && strcmp(name, "/data") == 0 &&
            write(3, "child", 5) == 5 ? 0 : 30;
    }
    if (chdir("/bin//.././data/") != 0 || getcwd(name, sizeof(name)) != 5 ||
        strcmp(name, "/data") != 0 || open("../bin/init", SCENE_O_WRONLY) != -SCENE_EROFS ||
        open("/data/too-long-name.txt", SCENE_O_RDONLY) != -SCENE_EINVAL ||
        open("/data", SCENE_O_RDONLY) != -SCENE_EISDIR ||
        open("/bin/init/..", SCENE_O_RDONLY) != -SCENE_ENOTDIR ||
        open((const char *)UINTPTR_MAX, SCENE_O_RDONLY) != -SCENE_EFAULT) {
        return 1;
    }
    int fd = open("../../bin/echo", SCENE_O_RDONLY);
    if (fd != 3 || read(fd, actual, 4) != 4 || memcmp(actual, "\x7f" "ELF", 4) != 0 ||
        close(fd) != 0) {
        return 2;
    }
    fd = open("/share/pinyin.bin", SCENE_O_RDONLY);
    if (fd != 3 || read(fd, actual, 4) != 4 || memcmp(actual, "PY01", 4) != 0 ||
        close(fd) != 0 || open("/share/plane.bin", SCENE_O_WRONLY) != -SCENE_EROFS ||
        listdir("/share", 0, name) != 1 || strcmp(name, "font.txt") != 0 ||
        listdir("/share", 4, name) != 1 || strcmp(name, "width.bin") != 0 ||
        listdir("/share", 5, name) != 0) {
        return 31;
    }
    const int result = round_trip();
    if (result != 0) {
        return result;
    }
    const unsigned create = SCENE_O_CREAT | SCENE_O_RDWR | SCENE_O_TRUNC;
    fd = open("test.dat", create);
    if (fd != 3 || write(fd, actual, sizeof(actual)) != sizeof(actual) || close(fd) != 0 ||
        open("test.dat", create) != 3 || read(3, actual, 1) != 0) {
        return 3;
    }
    const char *args[] = {"../bin/files", "inherit"};
    const int64_t child = spawn(2, args);
    struct scene_exit_status status;
    if (child <= 0 || waitpid((uint64_t)child, &status) != child || status.fault != 0 ||
        status.code != 0 || lseek(3, 0, SCENE_SEEK_CUR) != 5 ||
        lseek(3, 0, SCENE_SEEK_SET) != 0 || read(3, actual, 6) != 5 ||
        memcmp(actual, "child", 5) != 0 || close(3) != 0) {
        return 4;
    }
    char path[] = "filea";
    for (int i = 0; i < 17; ++i) {
        path[4] = (char)('a' + i);
        fd = open(path, create);
        if (fd != 3 || close(fd) != 0) {
            return 5;
        }
    }
    if (listdir(".", 18, name) != 1 || strcmp(name, "FILEQ") != 0 ||
        listdir(".", 19, name) != 0) {
        return 6;
    }
    for (int i = 3; i < (int)SCENE_FD_MAX; ++i) {
        if (open("ROUND.TXT", SCENE_O_RDONLY) != i) {
            return 7;
        }
    }
    if (open("ROUND.TXT", SCENE_O_RDONLY) != -SCENE_EMFILE) {
        return 8;
    }
    puts("VFS paths, truncation, inheritance and directory growth verified");
    return 0; /* Parent reaps all remaining references. */
}
