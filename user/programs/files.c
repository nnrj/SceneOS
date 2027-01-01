#include <scene.h>
#include <string.h>
#include <cells.h>
#include <scene/keys.h>
#include <copy.h>
#include "../browser/browser.h"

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

static int names(void) {
    const unsigned create = SCENE_O_CREAT | SCENE_O_EXCL | SCENE_O_RDWR;
    static const char folder[] = "资料 2026";
    static const char stored[] = "abcdefghijkl🚀.txt";
    static const char second[] = "abcdef друг.txt";
    static const char exact[] = "1234567890ABC";
    static const char exact2[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    struct scene_stat info;
    char name[SCENE_FILENAME_CAP];
    char maximum[SCENE_FILENAME_CAP + 3];
    for (size_t i = 0; i < 256; ++i) {
        memcpy(maximum + 3U * i, "文", 3);
    }
    maximum[768] = 0;
    if (open(maximum, create) != -SCENE_ENAMETOOLONG || mkdir("bad.") != -SCENE_EINVAL ||
        mkdir("bad ") != -SCENE_EINVAL || mkdir("bad*") != -SCENE_EINVAL ||
        mkdir("a\xed\xa0\x80") != -SCENE_EINVAL || mkdir("\xf4\x90\x80\x80") != -SCENE_EINVAL ||
        mkdir("\xe4\xb8") != -SCENE_EINVAL || mkdir("a\xc0\xaf") != -SCENE_EINVAL ||
        mkdir("\x80") != -SCENE_EINVAL || mkdir("\xef\xbf\xbd") || rmdir("\xef\xbf\xbd")) {
        return 70;
    }
    maximum[765] = 0;
    const int old = stat(folder, &info);
    if (old == -SCENE_ENOENT) {
        if (mkdir(folder) || chdir(folder) || open("abcdef~1.txt", create) != 3 || close(3) ||
            open(stored, create) != 3 || write(3, expected, sizeof(expected)) != sizeof(expected) ||
            close(3) || open(second, create) != 3 || close(3) ||
            open(exact, create) != 3 || close(3) || open(exact2, create) != 3 || close(3) ||
            open(maximum, create) != 3 || write(3, "UTF8", 4) != 4 || close(3)) {
            return 71;
        }
        puts("Created FAT32 Unicode names and aliases");
    } else if (old == 0 && !chdir(folder)) {
        puts("Found FAT32 Unicode names after reboot");
    } else {
        return 72;
    }
    if (listdir_ex(".", 1, name, sizeof(name)) != 1 || strcmp(name, stored) ||
        listdir_ex(".", 2, name, sizeof(name)) != 1 || strcmp(name, second) ||
        listdir_ex(".", 3, name, sizeof(name)) != 1 || strcmp(name, exact) ||
        listdir_ex(".", 4, name, sizeof(name)) != 1 || strcmp(name, exact2) ||
        listdir_ex(".", 5, name, sizeof(name)) != 1 || strcmp(name, maximum) ||
        listdir_ex(".", 6, name, sizeof(name)) != 0) {
        return 73;
    }
    name[0] = '!';
    if (listdir_ex(".", 5, name, sizeof(name) - 1U) != -SCENE_ENAMETOOLONG || name[0] != '!' ||
        listdir_ex(".", 5, (char *)UINTPTR_MAX, sizeof(name)) != -SCENE_EFAULT ||
        listdir_ex("/bin", 0, name, 0) != -SCENE_ENAMETOOLONG ||
        listdir(".", 5, name) != 1 || strcmp(name, "______~1") ||
        open(name, SCENE_O_RDONLY) != 3 || read(3, actual, 8) != 4 ||
        memcmp(actual, "UTF8", 4) || close(3)) {
        return 74;
    }
    if (open("ABCDEF~2.TXT", SCENE_O_RDONLY) != 3 ||
        unlink(stored) != -SCENE_EBUSY || rename(stored, "t") != -SCENE_EBUSY ||
        read(3, actual, sizeof(actual)) != sizeof(actual) ||
        memcmp(actual, expected, sizeof(actual)) || close(3) ||
        open("Abcdef ДРУГ.TXT", create) != -SCENE_EEXIST ||
        stat("abcDEF~3.txt", &info) || info.size != 0 ||
        mkdir("Été 𐐀") || mkdir("été 𐐨") != -SCENE_EEXIST ||
        rename("Été 𐐀", "été 𐐨/loop") != -SCENE_EINVAL || rmdir("ÉTÉ 𐐨")) {
        return 75;
    }
    if (open("Long temporary name", create | SCENE_O_PRIVATE) != 3 ||
        write(3, expected, sizeof(expected)) != sizeof(expected) ||
        publish(3, "another name.bin") || stat("Long temporary name", &info) != -SCENE_ENOENT ||
        rename("another name.bin", "../跨目录移动") || stat("../跨目录移动", &info) ||
        info.size != sizeof(expected) || rename("../跨目录移动", "short") ||
        rename("short", "删除 测试.txt") || unlink("删除 测试.txt") ||
        listdir_ex(".", 6, name, sizeof(name)) != 0 || chdir("..")) {
        return 76;
    }
    if (mkdir("目录甲") || mkdir("目录甲/目录乙") ||
        rename("目录甲/目录乙", "目录丙") || rename("目录丙", "目录甲/目录丁") ||
        rmdir("目录甲/目录丁") || rmdir("目录甲")) {
        return 77;
    }
    if (mkdir("aliases") || chdir("aliases")) {
        return 78;
    }
    char similar[] = "abcdef name A.txt";
    for (int i = 0; i < 12; ++i) {
        similar[12] = (char)('A' + i);
        if (open(similar, create) != 3 || write(3, similar + 12, 1) != 1 || close(3)) {
            return 79;
        }
    }
    if (open("ABCDE~10.TXT", SCENE_O_RDONLY) != 3 || read(3, name, 1) != 1 ||
        name[0] != 'J' || close(3) || unlink("abcdef~2.txt") ||
        open("abcdef reused.txt", create) != 3 || close(3) ||
        stat("abcdef~2.txt", &info) || info.size != 0 || unlink("abcdef reused.txt")) {
        return 80;
    }
    for (int i = 0; i < 12; ++i) {
        similar[12] = (char)('A' + i);
        if (unlink(similar) != (i == 1 ? -SCENE_ENOENT : 0)) {
            return 81;
        }
    }
    if (chdir("..") || rmdir("aliases")) {
        return 82;
    }
    puts("FAT32 UTF-16 boundaries, Unicode folds, aliases and long moves verified");
    return 0;
}

static int browser_text(void) {
    static struct browser b;
    if (!cells_init()) {
        return 90;
    }
    b.mode = DETAILS;
    const struct window_packet insert = {.operation = WINDOW_INSERT, .text = "文"};
    for (unsigned i = 0; i < 255; ++i) {
        edit_name(&b.edit, &insert);
    }
    b.size = strlen(b.edit.bytes);
    if (b.size != SCENE_FILENAME_CAP - 1U || b.edit.cursor != b.size || b.edit.invalid) {
        return 91;
    }
    memcpy(b.preview, b.edit.bytes, b.size);
    if (binary_data(&b) || show_page(&b, 0, 0) != 720U || show_page(&b, 720U, 0) != b.size) {
        return 92;
    }
    b.mode = REMOVE;
    if (show_page(&b, 0, 0) != b.size) {
        return 93;
    }
    for (unsigned i = 0; i < 86; ++i) {
        edit_name(&b.edit, &insert);
    }
    if (b.edit.invalid || b.edit.cursor != SCENE_PATH_CAP - 1U) {
        return 94;
    }
    edit_name(&b.edit, &insert);
    if (!b.edit.invalid || strlen(b.edit.bytes) != SCENE_PATH_CAP - 1U) {
        return 95;
    }
    edit_name(&b.edit, &(struct window_packet){.operation = WINDOW_KEY, .key = 3});
    edit_name(&b.edit, &(struct window_packet){.operation = WINDOW_INSERT, .text = "a🚀文"});
    edit_name(&b.edit, &(struct window_packet){.operation = WINDOW_KEY, .key = SCENE_SPECIAL_LEFT});
    edit_name(&b.edit, &(struct window_packet){.operation = WINDOW_KEY, .key = '\b'});
    if (b.edit.invalid || b.edit.cursor != 1U || strcmp(b.edit.bytes, "a文")) {
        return 96;
    }
    edit_name(&b.edit, &(struct window_packet){.operation = WINDOW_INSERT, .text = "b\xc2"});
    if (!b.edit.invalid || strcmp(b.edit.bytes, "a文")) {
        return 97;
    }
    b.mode = PREVIEW;
    b.size = PREVIEW_LIMIT;
    b.binary = binary_data(&b);
    if (!b.binary || show_page(&b, 0, 0) != 160U ||
        show_page(&b, PREVIEW_LIMIT - 1U, 0) != PREVIEW_LIMIT) {
        return 98;
    }
    b.edit = (struct editor){0};
    paste_name(&b.edit, "e\xcc\x81", 3);
    paste_name(&b.edit, "🚀", 4);
    edit_name(&b.edit, &(struct window_packet){.operation = WINDOW_KEY, .key = SCENE_SPECIAL_LEFT});
    edit_name(&b.edit, &(struct window_packet){.operation = WINDOW_KEY, .key = '\b'});
    if (b.edit.cursor || b.edit.invalid || strcmp(b.edit.bytes, "🚀")) {
        return 106;
    }
    select_name(&b.edit, "one.文.txt", 1);
    if (b.edit.anchor || b.edit.cursor != strlen("one.文")) {
        return 109;
    }
    paste_name(&b.edit, "新", 3);
    if (strcmp(b.edit.bytes, "新.txt") || b.edit.cursor != 3U || b.edit.anchor != 3U) {
        return 110;
    }
    select_name(&b.edit, ".hidden", 1);
    if (b.edit.cursor != 7U) {
        return 111;
    }
    paste_name(&b.edit, "e\xcc\x81🚀", 7);
    edit_name(&b.edit, &(struct window_packet){.operation = WINDOW_KEY,
        .x = SCENE_KEY_MODIFIER_SHIFT, .key = SCENE_SPECIAL_LEFT});
    if (b.edit.cursor != 3U || b.edit.anchor != 7U) {
        return 112;
    }
    paste_name(&b.edit, "a\xc2", 2);
    if (!b.edit.invalid || strcmp(b.edit.bytes, "e\xcc\x81🚀") || b.edit.cursor != 3U ||
            b.edit.anchor != 7U) {
        return 113;
    }
    b.binary = 0;
    memset(b.preview, 'x', 48U * 10U);
    b.preview[479] = 'e';
    memcpy(b.preview + 480, "\xcc\x81\r\nz", 5);
    b.size = 485;
    if (show_page(&b, 0, 0) != 484 || show_page(&b, 484, 0) != 485) {
        return 107;
    }
    b.size = PREVIEW_LIMIT;
    b.preview[0] = 'a';
    for (size_t i = 1; i < PREVIEW_LIMIT - 1; i += 2) {
        b.preview[i] = 0xcc;
        b.preview[i + 1] = 0x81;
    }
    b.preview[PREVIEW_LIMIT - 1] = 'b';
    if (show_page(&b, 0, 0) != PREVIEW_LIMIT) {
        return 108;
    }
    puts("Files long Unicode name, editor capacity and preview paging verified");
    return 0;
}

static int directory_versions(void) {
    const unsigned fresh = SCENE_O_CREAT | SCENE_O_EXCL | SCENE_O_RDWR;
    const char *left = "Directory observer";
    if (dir_revision("/share/sdk") || dir_revision("/") ||
        dir_revision("/share/cc.c") != -SCENE_ENOTDIR || dir_revision("absent") != -SCENE_ENOENT ||
        dir_revision((const char *)UINTPTR_MAX) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_DIR_REVISION, (uintptr_t)".", 1, 0, 0) != -SCENE_EINVAL ||
        mkdir(left) || mkdir("right")) return 120;
    int64_t a = dir_revision(left);
    int64_t b = dir_revision("right");
    if (a <= 0 || b <= 0 || a == b || dir_revision("DIRECT~1") != a ||
        open("DIRECT~1/one", fresh) != 3 || write(3, "1", 1) != 1 ||
        dir_revision(left) == a || dir_revision("right") != b) return 121;
    a = dir_revision(left);
    if (lseek(3, 0, SCENE_SEEK_SET) || write(3, "2", 1) != 1 || close(3) ||
        dir_revision(left) == a || dir_revision("right") != b) return 122;
    a = dir_revision(left);
    if (rename("DIRECT~1/one", "right/two") || dir_revision("right") == b ||
        dir_revision(left) == a) return 123;
    a = dir_revision(left);
    b = dir_revision("right");
    if (open("stage", fresh | SCENE_O_PRIVATE) != 3 || write(3, "X", 1) != 1 ||
        dir_revision(left) != a || dir_revision("right") != b ||
        publish(3, "DIRECT~1/from") || dir_revision(left) == a || dir_revision("right") != b ||
        unlink("DIRECT~1/from")) return 124;
    a = dir_revision(left);
    if (rmdir(left) || mkdir(left) || dir_revision(left) == a || rmdir(left) ||
        unlink("right/two") || rmdir("right")) return 125;
    puts("Directory revisions across aliases, rewrites, moves and publication verified");
    return 0;
}

static int guarded_actions(void) {
    const char *path = "old.txt";
    const unsigned create = SCENE_O_CREAT | SCENE_O_EXCL | SCENE_O_WRONLY;
    const int64_t before = fs_revision();
    if (before <= 0 || scene_call(SCENE_SYS_FS_REVISION, 1, 0, 0, 0) != -SCENE_EINVAL ||
        dir_index("/", before) != -SCENE_EINVAL || dir_index("/bin", before) != 0 ||
        dir_index("/share", before) != 2 || dir_index("/data", before) != 1 ||
        dir_index("/share/width.bin", before) != 14 || dir_index("test.dat", before) != 1 ||
        dir_index("资料 2026", before) != 20 ||
        dir_index("资料 2026/ABCDEF~2.TXT", before) != 1 ||
        dir_index((const char *)UINTPTR_MAX, before) != -SCENE_EFAULT ||
        fs_guarded(before, SCENE_SYS_EXIT, path, 0) != -SCENE_EINVAL ||
        fs_guarded(before, SCENE_SYS_UNLINK, path, 1) != -SCENE_EINVAL ||
        fs_guarded(before, SCENE_SYS_MKDIR, (const char *)UINTPTR_MAX, 0) != -SCENE_EFAULT ||
        fs_guarded(before, SCENE_SYS_OPEN, "/bin/echo", SCENE_O_WRONLY) != -SCENE_EROFS ||
        fs_revision() != before || fs_guarded(before, SCENE_SYS_OPEN, path, create) != 3 ||
        fs_revision() <= before || write(3, "old", 3) != 3 || close(3)) {
        return 83;
    }
    const int64_t selected = fs_revision();
    const char *args[] = {"/bin/files", "replace"};
    const int64_t pid = spawn(2, args);
    struct scene_exit_status status;
    if (pid <= 0 || waitpid((uint64_t)pid, &status) != pid || status.code || status.fault ||
        dir_index(path, selected) != -SCENE_EAGAIN ||
        fs_guarded(selected, SCENE_SYS_UNLINK, path, 0) != -SCENE_EAGAIN ||
        fs_guarded(selected, SCENE_SYS_RENAME, path, (uintptr_t)"moved") != -SCENE_EAGAIN ||
        fs_guarded(selected, SCENE_SYS_OPEN, path, SCENE_O_WRONLY | SCENE_O_TRUNC) != -SCENE_EAGAIN ||
        fs_guarded(selected, SCENE_SYS_MKDIR, "fresh", 0) != -SCENE_EAGAIN ||
        fs_guarded(selected, SCENE_SYS_CHDIR, "..", 0) != -SCENE_EAGAIN) {
        return 84;
    }
    const int64_t refreshed = fs_revision();
    if (refreshed <= selected || fs_guarded(refreshed, SCENE_SYS_OPEN, path, SCENE_O_RDWR) != 3 ||
        read(3, actual, 4) != 3 || memcmp(actual, "new", 3) ||
        fs_guarded(refreshed, SCENE_SYS_UNLINK, path, 0) != -SCENE_EBUSY ||
        open(path, SCENE_O_STABLE) != -SCENE_EBUSY ||
        open(path, SCENE_O_STABLE | SCENE_O_RDWR) != -SCENE_EINVAL ||
        lseek(3, 0, SCENE_SEEK_SET) || fs_revision() != refreshed ||
        write(3, "now", 3) != 3 || close(3) ||
        fs_guarded(refreshed, SCENE_SYS_UNLINK, path, 0) != -SCENE_EAGAIN ||
        fs_guarded(fs_revision(), SCENE_SYS_OPEN, path, SCENE_O_STABLE) != 3 ||
        dup2(3, 5) != 5 || close(3) || open(path, SCENE_O_RDONLY) != 3 ||
        close(3) || open("OLD.TXT", SCENE_O_WRONLY | SCENE_O_TRUNC) != -SCENE_EBUSY ||
        read(5, actual, 4) != 3 || memcmp(actual, "now", 3) || close(5) ||
        open(path, SCENE_O_WRONLY) != 3 || close(3) ||
        fs_guarded(fs_revision(), SCENE_SYS_MKDIR, "fresh", 0) ||
        fs_guarded(fs_revision(), SCENE_SYS_RENAME, path, (uintptr_t)"fresh/moved") ||
        fs_guarded(fs_revision(), SCENE_SYS_CHDIR, "fresh", 0) ||
        fs_guarded(fs_revision(), SCENE_SYS_UNLINK, "moved", 0) || chdir("..") ||
        fs_guarded(refreshed, SCENE_SYS_RMDIR, "fresh", 0) != -SCENE_EAGAIN ||
        fs_guarded(fs_revision(), SCENE_SYS_RMDIR, "fresh", 0)) {
        return 85;
    }
    puts("Guarded file actions rejected stale selections after replacement and rewrite");
    if (open("资料 2026/abcdefghijkl🚀.txt", SCENE_O_STABLE) != 3) {
        return 87;
    }
    const char *reader[] = {"/bin/files", "reader"};
    const int64_t other = spawn(2, reader);
    if (other <= 0 || waitpid((uint64_t)other, &status) != other || status.code || status.fault ||
        close(3) || open("资料 2026/ABCDEF~2.TXT", SCENE_O_WRONLY) != 3 || close(3)) {
        return 88;
    }
    puts("Stable readers, inherited handles, aliases and directory indices verified");
    return 0;
}

static int replaced;

static int replace_destination(uint64_t done) {
    if (!done || replaced) {
        return 1;
    }
    const char *args[] = {"/bin/files", "replace-directory"};
    const int64_t child = spawn(2, args);
    struct scene_exit_status status;
    replaced = child > 0 && waitpid((uint64_t)child, &status) == child &&
        !status.fault && !status.code;
    return replaced;
}

static int tracked_copy(void) {
    const unsigned create = SCENE_O_CREAT | SCENE_O_EXCL | SCENE_O_RDWR;
    const unsigned tracked = create | SCENE_O_PRIVATE | SCENE_O_TRACK_REVISION;
    struct scene_stat info;
    if (open("tmp", create | SCENE_O_TRACK_REVISION) != -SCENE_EINVAL ||
        open("tmp", tracked | SCENE_O_STABLE) != -SCENE_EINVAL ||
        open("tmp", tracked | 512U) != -SCENE_EINVAL ||
        fs_guarded(fs_revision(), SCENE_SYS_OPEN, "tmp", tracked) != 3 ||
        write(3, "1", 1) != 1 || dup2(3, 4) != 4 || write(4, "2", 1) != 1 ||
        publish(4, "two") != -SCENE_EBUSY || close(3) || publish(4, "two") ||
        open("two", SCENE_O_RDONLY) != 3 || read(3, actual, 3) != 2 ||
        memcmp(actual, "12", 2) || close(3) || unlink("two")) {
        return 101;
    }
    const unsigned update = SCENE_O_RDWR | SCENE_O_TRACK_REVISION;
    if (open("tmp", update) != -SCENE_ENOENT || open("tmp", update | SCENE_O_CREAT) != -SCENE_EINVAL ||
        open("tmp", create) != 3 || write(3, "v1", 2) != 2 || close(3) ||
        fs_guarded(fs_revision(), SCENE_SYS_OPEN, "tmp", update) != 3 ||
        open("tmp", SCENE_O_WRONLY) != 4 || write(4, "v2", 2) != 2 || close(4) ||
        write(3, "v3", 2) != -SCENE_EAGAIN || read(3, actual, 2) != 2 ||
        memcmp(actual, "v2", 2) || close(3) || open("tmp", update) != 3 ||
        write(3, "v3", 2) != 2 || publish(3, 0) != -SCENE_EBADF || close(3) || unlink("tmp")) {
        return 105;
    }
    if (open("tmp", tracked) != 3 || write(3, "x", 1) != 1 || mkdir("dest") ||
        write(3, "y", 1) != -SCENE_EAGAIN || lseek(3, 0, SCENE_SEEK_CUR) != 1 ||
        publish(3, "dest/new") != -SCENE_EAGAIN || publish(3, 0) ||
        stat("tmp", &info) != -SCENE_ENOENT) {
        return 102;
    }
    /* Change the destination after the final write but before publication.
     * The new directory has the same spelling as the original. */
    if (copy_file("round.txt", "dest/new", fs_revision(), replace_destination) != -SCENE_EAGAIN ||
        !replaced || stat("dest/new", &info) != -SCENE_ENOENT ||
        stat("original/new", &info) != -SCENE_ENOENT || rmdir("original") ||
        copy_file("round.txt", "dest/new", fs_revision(), 0) ||
        stat("dest/new", &info) || info.size != sizeof(expected) ||
        open("dest/new", SCENE_O_RDONLY) != 3 || read(3, actual, sizeof(actual)) != sizeof(actual) ||
        memcmp(actual, expected, sizeof(expected)) || close(3) || unlink("dest/new") || rmdir("dest")) {
        return 103;
    }
    puts("Tracked copy rejected destination replacement and discarded staging");
    return 0;
}

/* Eight processes append to one inherited file description while reading
 * another file through independent offsets. Run before closing the volume
 * test so the host can still check the exact persistent tree and both FATs. */
enum { WRITERS = 8, RUNS = 2, UNIT = 73 };

static int disk_peer(unsigned id) {
    unsigned bits = (unsigned)scene_cpu_available();
    if (!bits || bits > 255 || id >= WRITERS) {
        return 1;
    }
    for (unsigned i = 0; i < id; ++i) {
        bits &= bits - 1U;
        if (!bits) {
            bits = (unsigned)scene_cpu_available();
        }
    }
    const unsigned bit = bits & (0U - bits);
    struct scene_message token;
    if (scene_set_affinity(bit) || open("round.txt", SCENE_O_RDONLY) != 4 ||
        receive_message(&token, UINT64_MAX) != 1 || token.sender != (uint64_t)getppid()) {
        return 2;
    }
    for (unsigned round = 0; round < RUNS; ++round) {
        const unsigned offset = id * UNIT + round;
        if (scene_cpu_index() != __builtin_ctz(bit) ||
            lseek(4, offset, SCENE_SEEK_SET) != offset ||
            read(4, (void *)UINTPTR_MAX, UNIT) != -SCENE_EFAULT ||
            lseek(4, 0, SCENE_SEEK_CUR) != offset ||
            read(4, actual, UNIT) != UNIT) {
            return 3;
        }
        for (unsigned j = 0; j < UNIT; ++j) {
            if (actual[j] != (uint8_t)((offset + j) * 37U + 9U)) {
                return 4;
            }
            actual[j] = (uint8_t)(id + round * WRITERS + j);
        }
        if (write(3, actual, UNIT) != UNIT) {
            return 5;
        }
    }
    return 0;
}

static int shared_disk(void) {
    uint64_t peers[WRITERS];
    const int fd = open("many.dat", SCENE_O_CREAT | SCENE_O_EXCL | SCENE_O_RDWR | SCENE_O_APPEND);
    if (fd != 3) {
        return 0;
    }
    for (unsigned i = 0; i < WRITERS; ++i) {
        const char digit[] = {(char)('0' + i), 0};
        const char *args[] = {"/bin/files", "append", digit};
        const int64_t pid = spawn(3, args);
        if (pid <= 0) {
            return 0;
        }
        peers[i] = (uint64_t)pid;
    }
    for (unsigned i = 0; i < WRITERS; ++i) {
        if (send_message(peers[i], "g", 1, UINT64_MAX) != 1) {
            return 0;
        }
    }
    for (unsigned i = 0; i < WRITERS; ++i) {
        struct scene_exit_status status;
        if (waitpid(peers[i], &status) != (int64_t)peers[i] || status.code || status.fault) {
            return 0;
        }
    }
    const int length = WRITERS * RUNS * UNIT;
    if (lseek(fd, 0, SCENE_SEEK_CUR) != length || lseek(fd, 0, SCENE_SEEK_SET) ||
        read(fd, actual, sizeof(actual)) != length) {
        return 0;
    }
    unsigned next[WRITERS] = {0};
    for (unsigned i = 0; i < WRITERS * RUNS; ++i) {
        const uint8_t *record = actual + i * UNIT;
        const unsigned id = record[0] % WRITERS;
        if (record[0] >= WRITERS * RUNS || record[0] / WRITERS != next[id]++) {
            return 0;
        }
        for (unsigned j = 0; j < UNIT; ++j) {
            if (record[j] != (uint8_t)(record[0] + j)) {
                return 0;
            }
        }
    }
    return close(fd) == 0 && unlink("many.dat") == 0;
}

int main(int argc, char **argv) {
    char name[SCENE_NAME_MAX];
    if (argc == 3 && strcmp(argv[1], "append") == 0 && argv[2][0] >= '0' &&
        argv[2][0] <= '7' && !argv[2][1]) {
        return disk_peer((unsigned)(argv[2][0] - '0'));
    }
    if (argc == 2 && strcmp(argv[1], "replace-directory") == 0) {
        return open("ROUND.TXT", SCENE_O_WRONLY | SCENE_O_TRUNC) == -SCENE_EBUSY &&
            rename("dest", "original") == 0 && mkdir("dest") == 0 ? 0 : 104;
    }
    if (argc == 2 && strcmp(argv[1], "reader") == 0) {
        return close(3) == 0 &&
            open("资料 2026/ABCDEF~2.TXT", SCENE_O_WRONLY | SCENE_O_TRUNC) == -SCENE_EBUSY &&
            open("资料 2026/ABCDEF~2.TXT", SCENE_O_STABLE) == 3 &&
            read(3, actual, 2) == 2 && actual[0] == 9 && actual[1] == 46 ? 0 : 89;
    }
    if (argc == 2 && strcmp(argv[1], "replace") == 0) {
        return unlink("old.txt") == 0 &&
            open("old.txt", SCENE_O_CREAT | SCENE_O_EXCL | SCENE_O_WRONLY) == 3 &&
            write(3, "new", 3) == 3 && close(3) == 0 ? 0 : 86;
    }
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
    if (read(0, actual, 0) != 0 || read(0, actual, 1) != -SCENE_EAGAIN ||
        read(1, actual, 1) != -SCENE_EBADF || write(0, actual, 1) != -SCENE_EBADF ||
        dup2(0, 3) != 3 || read(3, actual, 1) != -SCENE_EAGAIN || close(3) != 0 ||
        chdir("/bin//.././data/") != 0 || getcwd(name, sizeof(name)) != 5 ||
        strcmp(name, "/data") != 0 || open("../bin/init", SCENE_O_WRONLY) != -SCENE_EROFS ||
        open("/data/too-long-name.txt", SCENE_O_RDONLY) != -SCENE_ENOENT ||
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
        listdir("/share", 0, name) != 1 || strcmp(name, "cc.c") != 0 ||
        listdir("/share", 1, name) != 1 || strcmp(name, "compiler") != 0 ||
        listdir("/share", 2, name) != 1 || strcmp(name, "font.txt") != 0 ||
        listdir("/share", 3, name) != 1 || strcmp(name, "fonts") != 0 ||
        listdir("/share/fonts", 0, name) != 1 || strcmp(name, "outline.bin") != 0 ||
        listdir("/share/fonts", 1, name) != 1 || strcmp(name, "outline.txt") != 0 ||
        listdir("/share/fonts", 2, name) != 0 ||
        open("/share/fonts/outline.bin", SCENE_O_RDONLY) != 3 ||
        read(3, actual, 4) != 4 || memcmp(actual, "SOF1", 4) || close(3) ||
        open("/share/fonts/outline.bin", SCENE_O_WRONLY) != -SCENE_EROFS ||
        listdir("/share", 4, name) != 1 || strcmp(name, "pinyin.bin") != 0 ||
        listdir("/share", 5, name) != 1 || strcmp(name, "plane.bin") != 0 ||
        listdir("/share", 6, name) != 1 || strcmp(name, "primes.c") != 0 ||
        listdir("/share", 7, name) != 1 || strcmp(name, "scene-arithmetic@1") != 0 ||
        listdir("/share", 8, name) != 1 || strcmp(name, "scene-c@1") != 0 ||
        listdir("/share", 9, name) != 1 || strcmp(name, "sdk") != 0 ||
        listdir("/share", 10, name) != 1 || strcmp(name, "unicode.txt") != 0 ||
        listdir("/share", 11, name) != 1 || strcmp(name, "units1.spk") != 0 ||
        listdir("/share", 12, name) != 1 || strcmp(name, "units2.spk") != 0 ||
        listdir("/share", 13, name) != 1 || strcmp(name, "upper.bin") != 0 ||
        listdir("/share", 14, name) != 1 || strcmp(name, "width.bin") != 0 ||
        listdir("/share", 15, name) != 1 || strcmp(name, "words.bin") != 0 ||
        listdir("/share", 16, name) != 1 || strcmp(name, "words.txt") != 0 ||
        listdir("/share", 17, name) != 0) {
        return 31;
    }
    struct scene_stat header;
    const int64_t revision = fs_revision();
    if (chdir("/share/sdk/include/scene") || stat(".", &header) ||
        header.type != SCENE_FILE_DIRECTORY || header.flags != SCENE_FILE_READ_ONLY ||
        listdir(".", 0, name) != 1 || strcmp(name, "abi.h") ||
        listdir(".", 1, name) != 1 || strcmp(name, "memory.h") ||
        listdir(".", 2, name) != 1 || strcmp(name, "newc.h") || listdir(".", 3, name) ||
        listdir("..", 1, name) != 1 || strcmp(name, "scene.h") ||
        listdir("..", 2, name) != 1 || strcmp(name, "scene") ||
        dir_index("memory.h", revision) != 1 || dir_index("../scene", revision) != 2 ||
        dir_index("../../boot.list", revision) != 0 || dir_index("../../include", revision) != 1 ||
        dir_index("../../src", revision) != 2 || dir_index("/share/sdk", revision) != 9 ||
        stat("/share/compiler/lexer.c", &header) || header.type != SCENE_FILE_REGULAR ||
        header.flags != SCENE_FILE_READ_ONLY || !header.size ||
        dir_index("../../src/cat.c", revision) != 0 || listdir_ex(".", 0, name, 5) != -SCENE_ENAMETOOLONG ||
        stat("../scene.h", &header) || header.type != SCENE_FILE_REGULAR ||
        header.flags != SCENE_FILE_READ_ONLY || open("abi.h", SCENE_O_STABLE) != 3 ||
        read(3, actual, 7) != 7 || memcmp(actual, "#ifndef", 7) || close(3) ||
        open("../scene", 0) != -SCENE_EISDIR || open("abi.h/..", 0) != -SCENE_ENOTDIR ||
        unlink("abi.h") != -SCENE_EROFS || mkdir("../new") != -SCENE_EROFS ||
        rename("abi.h", "/data/abi.h") != -SCENE_EROFS || chdir("../../../../data")) {
        return 119;
    }
    puts("Nested archive directories and header lookup verified");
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
        listdir(".", 21, name) != 0) {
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
    const int unicode = names();
    if (unicode != 0) {
        return unicode;
    }
    const int guarded = guarded_actions();
    if (guarded != 0) {
        return guarded;
    }
    const int checked = browser_text();
    if (checked) {
        return checked;
    }
    const int versions = directory_versions();
    if (versions) {
        return versions;
    }
    const int tracked = tracked_copy();
    if (tracked) {
        return tracked;
    }
    if (!shared_disk()) {
        return 110;
    }
    puts("Concurrent FAT32 shared append and isolated reader offsets verified");
    if (listdir(".", 19, name) != 1 || strcmp(name, "NOTES") ||
        listdir(".", 20, name) != 1 || strcmp(name, "资料 2026") || listdir(".", 21, name) != 0) {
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
