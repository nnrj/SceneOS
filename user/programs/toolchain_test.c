#include <scene.h>
#include <stdbool.h>
#include <string.h>

static int run(const char *line) {
    const char *args[] = {"/bin/sh", "-c", line};
    const int64_t pid = spawn(3, args);
    struct scene_exit_status status;
    if (pid <= 0 || waitpid((uint64_t)pid, &status) != pid || status.fault) {
        puts(line);
        return -1;
    }
    return status.code;
}

static bool identical(const char *first, const char *second) {
    const int a = open(first, SCENE_O_STABLE);
    const int b = open(second, SCENE_O_STABLE);
    if (a < 0 || b < 0) return false;
    char x[4096], y[4096];
    bool same = false;
    for (;;) {
        const int64_t n = read(a, x, sizeof(x));
        if (n < 0 || read(b, y, sizeof(y)) != n || memcmp(x, y, (size_t)n)) break;
        if (!n) {
            same = true;
            break;
        }
    }
    close(a);
    close(b);
    return same;
}

static bool output(const char *s) {
    char bytes[128];
    const int fd = open("/data/out", 0);
    if (fd < 0) return false;
    const int64_t n = read(fd, bytes, sizeof(bytes));
    close(fd);
    return n == (int64_t)strlen(s) && !memcmp(s, bytes, (size_t)n);
}

int main(void) {
    puts("Starting native compiler");
    if (run("cc /share/cc.c /data/one.spk self 1") ||
        run("pkg install /data/one.spk")) return 1;
    puts("Running native compiler generation one");
    if (run("pkg run self /share/cc.c /data/two.spk self 1") ||
        !identical("/data/one.spk", "/data/two.spk") ||
        run("pkg check /data/two.spk")) return 2;
    puts("Native compiler rebuilt itself byte for byte");
    if (run("cc /share/primes.c /data/seed.spk primes 1") ||
        run("pkg run self /share/primes.c /data/prime.spk primes 1") ||
        !identical("/data/seed.spk", "/data/prime.spk") ||
        run("pkg install /data/prime.spk") ||
        run("pkg run primes 24 > /data/out") || !output("2\n3\n5\n7\n11\n13\n17\n19\n23\n") ||
        run("pkg run primes 4097") != 2 ||
        run("pkg run primes 1000 | wc > /data/out") || !output("168 168 643\n")) return 3;
    puts("Generated PIE recursion, arguments, arrays and pipes verified");
    if (run("echo 'int main(void){puts(\"guest\");return 7;}' > /data/new.c") ||
        run("pkg run self /data/new.c /data/new.spk hello 2") ||
        run("pkg install /data/new.spk") ||
        run("pkg run hello > /data/out") != 7 || !output("guest\n")) return 4;
    if (run("cc /data/new.c /data/out hello 3") != 2 || !output("guest\n") ||
        run("pkg run self /data/new.c /data/out bad 4294967296") != 2) return 5;
    for (unsigned i = 0; i < 10; ++i) {
        char line[] = "pkg run self /share/bad0.c /data/bad.spk bad 1";
        line[23] = (char)('0' + i);
        struct scene_stat st;
        if (run(line) != 2 || stat("/data/bad.spk", &st) != -SCENE_ENOENT) {
            puts(line);
            return 6;
        }
    }
    puts("Compiler diagnostics and exclusive output publication verified");
    return 0;
}
