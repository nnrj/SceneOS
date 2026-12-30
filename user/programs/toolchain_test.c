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

static bool cannot_link(const char *line) {
    struct scene_stat st;
    if (run(line) == 2 && stat("/data/bad.spk", &st) == -SCENE_ENOENT) return true;
    puts(line);
    return false;
}

static bool invalid_objects(void) {
    if (!cannot_link("pkg run self -o /data/bad.spk bad 1 /data/first.o /data/shared.o") ||
        !cannot_link("pkg run self -static /data/bad.spk /data/sh.o") ||
        !cannot_link("pkg run self -static /data/bad.spk /data/sh.o /data/runtime.o") ||
        !cannot_link("pkg run self -o /data/bad.spk bad 1 /data/second.o") ||
        !cannot_link("pkg run self -o /data/bad.spk bad 1 /data/first.o /data/first.o") ||
        !cannot_link("pkg run self -o /data/bad.spk bad 1 /data/sh.spk") ||
        run("pkg run self -o /data/out bad 1 /data/sh.o") != 2 || !output("two files\n")) return false;
    /* Mutate single fields in a guest-produced object. Every other input
     * remains valid, including the module defining its unresolved symbols. */
    uint8_t buf[4096];
    int fd = open("/data/first.o", SCENE_O_STABLE);
    if (fd < 0) return false;
    const int64_t n = read(fd, buf, sizeof(buf));
    if (close(fd) || n < 704 || n >= (int64_t)sizeof(buf)) return false;
    uint64_t rel, sym, names;
    memcpy(&rel, buf + 64 * 5 + 24, 8);
    memcpy(&sym, buf + 64 * 6 + 24, 8);
    memcpy(&names, buf + 64 * 8 + 24, 8);
    if (rel >= (uint64_t)n - 48 || sym >= (uint64_t)n - 48 || !names || names >= (uint64_t)n)
        return false;
    uint64_t span;
    uint32_t first_global;
    memcpy(&span, buf + 64 * 5 + 32, 8);
    memcpy(&first_global, buf + 64 * 6 + 44, 4);
    if (span > (uint64_t)n - rel || span % 24) return false;
    size_t local_addend = 0, named_addend = 0, tls_reloc = 0, tls_symbol = 0;
    for (size_t at = rel; at < rel + span; at += 24) {
        uint32_t symbol;
        memcpy(&symbol, buf + at + 12, 4);
        if (buf[at + 8] == 23) {
            if (symbol < first_global) continue;
            tls_reloc = at;
            tls_symbol = sym + 24U * symbol;
        } else if (symbol < first_global) local_addend = at + 23;
        else named_addend = at + 23;
    }
    if (!local_addend || !named_addend || !tls_reloc || !tls_symbol || tls_symbol + 24 > (uint64_t)n)
        return false;
    const size_t offsets[] = {
        47, 64 * 2 + 31, 64 * 5 + 40, sym + 30, names - 1,
        rel + 7, rel + 8, rel + 15, local_addend, named_addend,
        tls_reloc + 8, tls_reloc + 16, tls_symbol + 4, 64 * 10 + 34
    };
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        const uint8_t mask = offsets[i] == tls_symbol + 4 ? 7 : 0x80;
        buf[offsets[i]] ^= mask;
        fd = open("/data/bad.o", SCENE_O_WRONLY | SCENE_O_CREAT | SCENE_O_EXCL);
        if (fd < 0 || write_all(fd, buf, (size_t)n) || close(fd) ||
            !cannot_link("pkg run self -o /data/bad.spk bad 1 /data/bad.o /data/second.o /data/shared.o") ||
            unlink("/data/bad.o")) return false;
        buf[offsets[i]] ^= mask;
    }
    puts("Missing, duplicate, malformed and conflicting link inputs rejected");
    return true;
}

static bool assembler_errors(void) {
    for (unsigned i = 0; i < 18; ++i) {
        char line[] = "pkg run self -a /share/invalid00.asm /data/bad.o";
        const size_t first = sizeof("pkg run self -a /share/invalid") - 1;
        line[first] = (char)('0' + i / 10);
        line[first + 1] = (char)('0' + i % 10);
        struct scene_stat st;
        if (run(line) != 2 || stat("/data/bad.o", &st) != -SCENE_ENOENT) {
            puts(line);
            return false;
        }
    }
    puts("Invalid assembly rejected without publishing objects");
    return true;
}

static bool objects(void) {
    static const char *const lines[] = {
        "pkg run self -c /share/cc.c /data/cc.o",
        "pkg run self -o /data/linked.spk self 1 /data/cc.o",
        "pkg run self -c /share/sdk/src/sh.c /data/sh.o",
        "pkg run self -c /share/sdk/src/mkinit.c /data/mkinit.o",
        "cc -c /share/sdk/src/sh.c /data/seed.o",
        "pkg run self -c /share/sdk/src/string.c /data/str.o",
        "pkg run self -c /share/sdk/src/memory.c /data/mem.o",
        "pkg run self -c /share/sdk/src/runtime.c /data/libc.o",
        "pkg run self -a /share/sdk/src/memory.asm /data/memory.o",
        "pkg run self -a /share/sdk/src/runtime.asm /data/runtime.o",
        "pkg run self -a /share/sdk/src/runtime.asm /data/shared.o -D SCENE_SHARED",
        "pkg run self -a /share/sdk/src/kernel/halt.asm /data/halt.o",
        "pkg run self -a /share/sdk/src/kernel/descriptors.asm /data/desc.o",
        "pkg run self -a /share/sdk/src/kernel/user.asm /data/user.o",
        "pkg run self -a /share/sdk/src/kernel/context.asm /data/context.o",
        "pkg run self -a /share/sdk/src/kernel/exceptions.asm /data/except.o",
        "pkg run self -a /share/sdk/src/kernel/interrupts.asm /data/irq.o",
        "pkg run self -static /data/sh.elf /data/runtime.o /data/sh.o /data/libc.o /data/str.o /data/mem.o /data/memory.o",
        "pkg run self -static /data/mkinit.elf /data/runtime.o /data/mkinit.o /data/libc.o /data/str.o /data/mem.o /data/memory.o",
        "pkg run self -static /data/cc.elf /data/runtime.o /data/cc.o /data/libc.o /data/str.o /data/mem.o /data/memory.o",
        "pkg run self -o /data/sh.spk sh 1 /data/sh.o /data/str.o /data/mem.o /data/memory.o",
        "pkg run self -o /data/alt.spk sh 1 /data/sh.o /data/str.o /data/mem.o /share/arch.o",
        "pkg install /data/sh.spk",
        "pkg run self -c /share/first.c /data/first.o",
        "pkg run self -c /share/second.c /data/second.o",
        "pkg run self -o /data/multi.spk multi 1 /data/second.o /data/first.o /data/shared.o",
        "pkg run self -static /data/multi.elf /data/runtime.o /data/first.o /data/second.o /data/libc.o /data/str.o /data/mem.o /data/memory.o",
        "pkg install /data/multi.spk",
        "pkg run multi > /data/out",
    };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
        if (run(lines[i])) {
            puts(lines[i]);
            return false;
        }
    }
    if (!identical("/data/sh.spk", "/data/alt.spk") ||
        !identical("/data/linked.spk", "/data/one.spk") ||
        !identical("/data/sh.o", "/data/seed.o") || !output("two files\n")) return false;
    puts("Assembled all normal kernel units from SDK sources");
    puts("Relinked compiler identical, cross-file globals and private names verified");
    puts("Linked static compiler, shell and cross-file TLS with original libc");
    return true;
}

static bool shell(void) {
    if (run("pkg run sh -c \"pkg run echo 'a b|c' | pkg run upper > /data/out\"") ||
        !output("A B|C\n") ||
        run("pkg run sh -c 'echo end >>/data/out'") || !output("A B|C\nend\n") ||
        run("pkg run sh -c 'cat </data/out | wc >/data/count'") ||
        run("pkg run sh -c 'cat /data/count >/data/out'") || !output("2 3 10\n") ||
        run("pkg run sh -c 'echo bad |'") != 2 ||
        run("pkg run sh -c 'no-such-tool'") != 127 ||
        run("pkg run sh -c 'cat /data/notthere'") != 1) return false;
    /* Exercise the prompt loop with real stdin. cd must affect subsequent
     * children and exit must stop before the trailing command. */
    const char script[] = "cd /data\npwd\necho test | upper\nexit\necho unreachable\n";
    const int fd = open("/data/check.sh", SCENE_O_WRONLY | SCENE_O_CREAT | SCENE_O_EXCL);
    if (fd < 0 || write_all(fd, script, sizeof(script) - 1) || close(fd)) return false;
    const char fail[] = "echo before\nno-such-command\necho unreachable\n";
    const int bad = open("/data/stop.sh", SCENE_O_WRONLY | SCENE_O_CREAT | SCENE_O_EXCL);
    if (bad < 0 || write_all(bad, fail, sizeof(fail) - 1) || close(bad) ||
        run("pkg run sh -e </data/stop.sh >/data/out") != 127 || !output("before\n") ||
        unlink("/data/stop.sh")) return false;
    return !run("pkg run sh -e </data/check.sh >/data/out") && output("/data\nTEST\n") &&
        !run("pkg run sh </data/check.sh >/data/out") &&
        output("/ $ /data $ /data\n/data $ TEST\n/data $ ");
}

static bool commands(void) {
    static const char *const builds[] = {
        "pkg run self /share/sdk/src/cat.c /data/cat.spk cat 1", "pkg install /data/cat.spk",
        "pkg run self /share/sdk/src/echo.c /data/echo.spk echo 1", "pkg install /data/echo.spk",
        "pkg run self /share/sdk/src/ls.c /data/ls.spk ls 1", "pkg install /data/ls.spk",
        "pkg run self /share/sdk/src/pwd.c /data/pwd.spk pwd 1", "pkg install /data/pwd.spk",
        "pkg run self /share/sdk/src/upper.c /data/upper.spk upper 1", "pkg install /data/upper.spk",
        "pkg run self /share/sdk/src/wc.c /data/wc.spk wc 1", "pkg install /data/wc.spk",
    };
    for (size_t i = 0; i < sizeof(builds) / sizeof(builds[0]); ++i) {
        if (run(builds[i])) {
            puts(builds[i]);
            return false;
        }
    }
    /* Shell opens redirects after starting the left process. A whole-volume
     * guard here used to race both creation and truncation of the output. */
    for (unsigned i = 0; i < 4; ++i) {
        if (run("pkg run echo hello | pkg run upper > /data/out") || !output("HELLO\n")) {
            return false;
        }
    }
    return !run("pkg run echo one 'hello world' | pkg run upper > /data/out") &&
        output("ONE HELLO WORLD\n") &&
        !run("pkg run cat /data/out | pkg run wc > /data/stats") &&
        !run("pkg run cat /data/stats > /data/out") && output("1 3 16\n") &&
        !run("pkg run pwd > /data/out") && output("/\n") &&
        !run("pkg run ls -p /share/sdk/include > /data/out") &&
        output("errno.h\nscene.h\nscene/\nstring.h\n") &&
        run("pkg run cat /data/missing /data/stats > /data/out") == 1 && output("1 3 16\n") &&
        run("pkg run wc -x") == 1 && run("pkg run ls /data/missing") == 1;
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
    if (run("pkg run self /share/layout.c /data/layout.spk layout 1") ||
        run("pkg install /data/layout.spk") || run("pkg run layout")) return 8;
    if (!objects() || !invalid_objects() || !assembler_errors()) return 10;
    if (!commands()) return 7;
    puts("Six system commands built from original sources and executed");
    if (!shell()) return 9;
    puts("Guest-built shell ran commands, pipelines, redirection, cd and exit");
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
    for (unsigned i = 0; i < 29; ++i) {
        char line[] = "pkg run self /share/bad00.c /data/bad.spk bad 1";
        line[23] = (char)('0' + i / 10);
        line[24] = (char)('0' + i % 10);
        struct scene_stat st;
        if (run(line) != 2 || stat("/data/bad.spk", &st) != -SCENE_ENOENT) {
            puts(line);
            return 6;
        }
    }
    puts("Compiler diagnostics and exclusive output publication verified");
    return 0;
}
