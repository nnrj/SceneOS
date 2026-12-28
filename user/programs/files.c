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
        if (fd != 3) {
            return fd < 0 ? 100 - fd : 10;
        }
        const int64_t written = write(fd, expected, 1025);
        if (written != 1025) {
            return written < 0 ? 300 - (int)written : 13;
        }
        if (lseek(fd, -515, SCENE_SEEK_END) != 510 ||
            write(fd, "bad!", 4) != 4 || lseek(fd, 510, SCENE_SEEK_SET) != 510 ||
            write(fd, expected + 510, 4) != 4 || close(fd) != 0) {
            return 14;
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

static int directories(void) {
    const unsigned create = SCENE_O_CREAT | SCENE_O_RDWR | SCENE_O_TRUNC;
    struct scene_stat info;
    char name[SCENE_NAME_MAX];
    if (stat("/bin/init", &info) != 0 || info.type != SCENE_FILE_REGULAR ||
        info.size < 64U || info.flags != (SCENE_FILE_READ_ONLY | SCENE_FILE_EXECUTABLE) ||
        stat("/share/plane.bin", &info) != 0 || info.flags != SCENE_FILE_READ_ONLY ||
        stat("round.txt", &info) != 0 || info.size != 1301U || info.flags != 0 ||
        stat("round.txt", (struct scene_stat *)UINTPTR_MAX) != -SCENE_EFAULT ||
        stat("round.txt/", &info) != -SCENE_ENOTDIR || mkdir("round.txt") != -SCENE_EEXIST ||
        mkdir("round.txt/sub") != -SCENE_ENOTDIR || mkdir("absent/../bad") != -SCENE_ENOENT ||
        mkdir("../bin/bad") != -SCENE_EROFS || unlink("/bin/echo") != -SCENE_EROFS ||
        mkdir((const char *)UINTPTR_MAX) != -SCENE_EFAULT || rmdir("/data/") != -SCENE_EBUSY ||
        rmdir("round.txt") != -SCENE_ENOTDIR || unlink("missing") != -SCENE_ENOENT) {
        return 40;
    }
    const int old = stat("notes", &info);
    if (old == -SCENE_ENOENT) {
        if (mkdir("notes/") != 0 || mkdir("NOTES/sub") != 0 ||
            open("notes/sub/keep.txt", create) != 3 ||
            write(3, expected, sizeof(expected)) != sizeof(expected) || close(3) != 0) {
            return 41;
        }
        puts("Created nested FAT32 archive");
    } else if (old == 0) {
        puts("Found nested FAT32 archive after reboot");
    } else {
        return 42;
    }
    if (mkdir("nOTes") != -SCENE_EEXIST || stat("notes/sub", &info) ||
        info.type != SCENE_FILE_DIRECTORY || info.size != 0 ||
        open("notes", SCENE_O_RDONLY) != -SCENE_EISDIR ||
        rmdir("notes") != -SCENE_ENOTEMPTY || unlink("notes/sub") != -SCENE_EISDIR ||
        chdir("notes//sub/./../sub/") != 0 || getcwd(name, sizeof(name)) != 15 ||
        strcmp(name, "/data/notes/sub") != 0 || listdir(".", 0, name) != 1 ||
        strcmp(name, "KEEP.TXT") != 0 || listdir(".", 1, name) != 0 ||
        open("../SUB/keep.txt", SCENE_O_RDONLY) != 3 ||
        read(3, actual, sizeof(actual)) != sizeof(actual) ||
        memcmp(expected, actual, sizeof(actual)) || unlink("keep.txt") != -SCENE_EBUSY ||
        close(3) != 0 || chdir("../..") != 0) {
        return 43;
    }
    if (mkdir("scratch") || chdir("scratch") || rmdir("../SCRATCH") != -SCENE_EBUSY ||
        rmdir(".") != -SCENE_EBUSY || open("busy", create) != 3) {
        return 44;
    }
    const char *args[] = {"../../bin/files", "busy"};
    const int64_t pid = spawn(2, args);
    struct scene_message message;
    struct scene_exit_status status;
    if (pid <= 0 || close(3) || chdir("..") ||
        receive_message(&message, UINT64_MAX) != 1 || message.sender != (uint64_t)pid ||
        unlink("SCRATCH/BUSY") != -SCENE_EBUSY || rmdir("SCRATCH") != -SCENE_EBUSY ||
        rename("scratch/busy", "gone") != -SCENE_EBUSY ||
        rename("SCRATCH", "moved") != -SCENE_EBUSY ||
        send_message((uint64_t)pid, "y", 1, UINT64_MAX) != 1 ||
        waitpid((uint64_t)pid, &status) != pid || status.code != 0 || status.fault != 0 ||
        unlink("scratch/busy") != 0 || chdir("scratch") != 0) {
        return 45;
    }
    char file[] = "itema";
    for (int i = 0; i < 18; ++i) {
        file[4] = (char)('a' + i);
        if (open(file, create) != 3 || (i == 4 &&
            write(3, expected, sizeof(expected)) != sizeof(expected)) || close(3) != 0) {
            return 46;
        }
    }
    if (listdir(".", 17, name) != 1 || strcmp(name, "ITEMR") != 0 ||
        listdir(".", 18, name) != 0 || unlink("iteme") ||
        open("itemr", SCENE_O_RDONLY) != 3 || close(3) ||
        open("reused", create) != 3 || close(3) || listdir(".", 4, name) != 1 ||
        strcmp(name, "REUSED") != 0 || unlink("reused") || chdir("..") ||
        rmdir("scratch") != -SCENE_ENOTEMPTY) {
        return 47;
    }
    char item[] = "scratch/itema";
    for (int i = 0; i < 18; ++i) {
        item[12] = (char)('a' + i);
        if (unlink(item) != (i == 4 ? -SCENE_ENOENT : 0)) {
            return 48;
        }
    }
    if (rmdir("scratch/") || stat("scratch", &info) != -SCENE_ENOENT ||
        listdir("notes", 0, name) != 1 || strcmp(name, "SUB") ||
        stat("/data/notes/sub/keep.txt", &info) || info.size != sizeof(expected)) {
        return 49;
    }
    puts("Nested directories, deletion, slot reuse, inherited handles and stat verified");
    return 0;
}

static int moves(void) {
    const unsigned create = SCENE_O_CREAT | SCENE_O_WRONLY | SCENE_O_EXCL;
    const unsigned staging = create | SCENE_O_PRIVATE;
    struct scene_stat info;
    if (open("Round.txt", create | SCENE_O_TRUNC) != -SCENE_EEXIST ||
        open("bad", SCENE_O_EXCL | SCENE_O_WRONLY) != -SCENE_EINVAL ||
        open("bad", SCENE_O_CREAT | SCENE_O_WRONLY | SCENE_O_PRIVATE) != -SCENE_EINVAL ||
        rename("round.txt", "test.dat") != -SCENE_EEXIST ||
        rename("round.txt", "ROUND.txt") || rename("round.txt", "absent/") != -SCENE_ENOENT ||
        rename("/bin/init", "bad") != -SCENE_EROFS ||
        rename("notes", "/bin/bad") != -SCENE_EROFS ||
        rename("/data", "data") != -SCENE_EBUSY || rename("notes", ".") != -SCENE_EBUSY ||
        rename("notes", (const char *)UINTPTR_MAX) != -SCENE_EFAULT ||
        rename("notes", "NoTeS/./sub/loop") != -SCENE_EINVAL ||
        rename("notes", "NOTES/sub/../loop") != -SCENE_EINVAL ||
        chdir("notes/sub") || rename("/data/NOTES", "/data/temp") != -SCENE_EBUSY ||
        chdir("/data")) {
        return 60;
    }
    if (rename("notes/sub/keep.txt", "notes/keep2") ||
        stat("notes/sub/keep.txt", &info) != -SCENE_ENOENT ||
        rename("notes/keep2", "notes/other") || rename("notes/other", "notes/sub/keep.txt") ||
        rename("NOTES/sub", "newsub") || chdir("newsub/..") ||
        stat("newsub/keep.txt", &info) || info.size != sizeof(expected) ||
        rename("newsub", "notes/sub") || stat("newsub", &info) != -SCENE_ENOENT ||
        open("notes/sub/keep.txt", SCENE_O_RDONLY) != 3 ||
        read(3, actual, sizeof(actual)) != sizeof(actual) ||
        memcmp(expected, actual, sizeof(expected)) || publish(3, 0) != -SCENE_EBADF || close(3)) {
        return 61;
    }
    if (open("stage", staging) != 3 || write(3, expected, sizeof(expected)) != sizeof(expected) ||
        dup2(3, 4) != 4 || publish(3, 0) != -SCENE_EBUSY || close(4) ||
        open("stage", SCENE_O_RDONLY) != -SCENE_EBUSY ||
        open("stage", SCENE_O_WRONLY | SCENE_O_TRUNC) != -SCENE_EBUSY ||
        publish(3, (const char *)UINTPTR_MAX) != -SCENE_EFAULT ||
        publish(3, "ROUND.TXT") != -SCENE_EEXIST || publish(3, "notes/new") ||
        close(3) != -SCENE_EBADF || stat("stage", &info) != -SCENE_ENOENT ||
        stat("notes/new", &info) || info.size != sizeof(expected) || unlink("notes/new")) {
        return 62;
    }
    if (open("stage", staging) != 3 || write(3, "data", 4) != 4) {
        return 63;
    }
    const char *args[] = {"/bin/files", "compete"};
    const int64_t pid = spawn_io(2, args, 0, 1);
    struct scene_exit_status status;
    if (pid <= 0 || waitpid((uint64_t)pid, &status) != pid || status.fault || status.code ||
        publish(3, "LATE") != -SCENE_EEXIST || publish(3, 0) || stat("stage", &info) != -SCENE_ENOENT ||
        open("late", SCENE_O_RDONLY) != 3 || read(3, actual, 8) != 5 ||
        memcmp(actual, "child", 5) || close(3) || unlink("late")) {
        return 64;
    }
    puts("FAT32 rename, reparent, ancestor guards and exclusive publication verified");
    return 0;
}

int main(int argc, char **argv) {
    char name[SCENE_NAME_MAX];
    if (argc == 2 && strcmp(argv[1], "compete") == 0) {
        return open("stage", SCENE_O_WRONLY | SCENE_O_TRUNC) == -SCENE_EBUSY &&
            open("late", SCENE_O_WRONLY | SCENE_O_CREAT | SCENE_O_EXCL) == 3 &&
            write(3, "child", 5) == 5 && close(3) == 0 ? 0 : 65;
    }
    if (argc == 2 && strcmp(argv[1], "busy") == 0) {
        const uint64_t parent = (uint64_t)getppid();
        struct scene_message message;
        return getcwd(name, sizeof(name)) == 13 && strcmp(name, "/data/scratch") == 0 &&
            send_message(parent, "x", 1, 0) == 1 &&
            receive_message(&message, UINT64_MAX) == 1 && message.sender == parent &&
            write(3, "busy", 4) == 4 ? 0 : 51;
    }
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
        listdir(".", 20, name) != 0) {
        return 6;
    }
    const int nested = directories();
    if (nested != 0) {
        return nested;
    }
    const int moved = moves();
    if (moved != 0) {
        return moved;
    }
    if (listdir(".", 19, name) != 1 || strcmp(name, "NOTES") ||
        listdir(".", 20, name) != 0) {
        return 50;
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
