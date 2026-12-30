#include <scene.h>
#include <string.h>

static int run(const char *line) {
    const char *args[] = {"/bin/sh", "-c", line};
    const int64_t pid = spawn_io(3, args, 0, 1);
    struct scene_exit_status status;
    return pid > 0 && waitpid((uint64_t)pid, &status) == pid && status.fault == 0
        ? status.code : -1;
}

static int check(const char *path, const char *expected) {
    const int fd = open(path, SCENE_O_RDONLY);
    char bytes[128];
    if (fd < 0) {
        return 0;
    }
    const int64_t n = read(fd, bytes, sizeof(bytes));
    close(fd);
    return (int64_t)strlen(expected) == n && memcmp(bytes, expected, (size_t)n) == 0;
}

static int compatibility(void) {
    struct {
        struct scene_abi_info info;
        uint64_t canary;
    } data = {.canary = 99};
    const uintptr_t pointer = (uintptr_t)&data.info;
    if (scene_abi_query(0) != 32 || scene_call(SCENE_SYS_ABI, pointer, 31, 0, 0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_ABI, 0, 32, 0, 0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_ABI, pointer, 32, 1, 0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_ABI, UINTPTR_MAX, 32, 0, 0) != -SCENE_EFAULT ||
        scene_call(SCENE_SYS_ABI, pointer, sizeof(data), 0, 0) != 32 ||
        data.info.major != 1 || data.info.minor < 1 || data.info.machine != 62 || data.info.bytes != 32 ||
        data.info.page_size != 4096 || data.info.reserved || data.canary != 99 ||
        (data.info.calls[0] & ((UINT64_C(2) << 55) - 1)) != (UINT64_C(2) << 55) - 2 ||
        scene_call(SCENE_SYS_PROJECT, 0, 0, 0, 0) != -SCENE_EACCES ||
        scene_call(SCENE_SYS_COMPOSE, 0, 0, 0, 0) != -SCENE_EACCES ||
        scene_call(SCENE_SYS_PRESENT_SCALED, 0, 0, 0, 0) != -SCENE_EACCES ||
        scene_call(UINT64_MAX, 0, 0, 0, 0) != -SCENE_ENOSYS) {
        return 1;
    }
    if (run("abi 1 > /data/compat") || !check("/data/compat", "implemented\n") ||
        run("abi 127 > /data/compat") != 1 || !check("/data/compat", "absent\n") ||
        run("abi 128") != 2 || run("legacy-sh -c 'echo one two | legacy-upper > /data/compat'") ||
        !check("/data/compat", "ONE TWO\n") ||
        run("legacy-sh -c 'cat < /data/compat | legacy-wc > /data/count'") ||
        !check("/data/count", "1 2 8\n") || run("legacy-sh -c nonexistent") != 127 ||
        run("legacy-calc '(1.5+2)*3' | legacy-upper > /data/compat") ||
        !check("/data/compat", "10.5\n") || run("legacy-calc 1/0") != 2) {
        return 2;
    }
    if (run("pkg install /share/legacy.spk > /data/compat") ||
        !check("/data/compat", "units 1\n") ||
        run("pkg run units 1 mi km > /data/compat") || !check("/data/compat", "1.609344\n") ||
        unlink("/data/compat") || unlink("/data/count")) {
        return 3;
    }
    return 0;
}

static int interactive(void) {
    const char *args[] = {"/bin/sh"};
    int input[2];
    int output[2];
    if (pipe(input) != 0 || pipe(output) != 0) {
        return 0;
    }
    const int64_t pid = spawn_io(1, args, input[0], output[1]);
    close(input[0]);
    close(output[1]);
    static const char script[] = "cd /data\npwd\necho test|upper\nexit\n";
    if (pid < 0 || write_all(input[1], script, sizeof(script) - 1U) != 0) {
        return 0;
    }
    close(input[1]);
    char result[256];
    size_t used = 0;
    while (used < sizeof(result) - 1U) {
        const int64_t n = read(output[0], result + used, sizeof(result) - 1U - used);
        if (n < 0) {
            return 0;
        }
        if (n == 0) {
            break;
        }
        used += (size_t)n;
    }
    result[used] = 0;
    close(output[0]);
    struct scene_exit_status status;
    return waitpid((uint64_t)pid, &status) == pid && status.code == 0 && status.fault == 0 &&
        strcmp(result, "/ $ /data $ /data\n/data $ TEST\n/data $ ") == 0;
}

extern int stream_test(void);
extern int stream_peer(int argc, char **argv);
extern int request_test(void);
extern int automation_test(void);
extern int intent_test(void);
extern int link_test(void);
extern int request_peer_test(char mode);

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "request")) {
        return request_peer_test(argv[2][0]);
    }
    if (argc > 1) {
        return stream_peer(argc, argv);
    }
    const int legacy = compatibility();
    if (legacy) {
        return 600 + legacy;
    }
    puts("ABI discovery, frozen shell, filters, PIE and package verified");
    const int linking = link_test();
    if (linking) {
        return 500 + linking;
    }
    puts("ELF dependencies, constructors, dynamic TLS, RELRO, NX and rejection verified");
    const int requests = request_test();
    if (requests) {
        return 70 + requests;
    }
    puts("Service FIFO, sender identity, cycles, expiry, faults and revocation verified");
    const int automation = automation_test();
    if (automation) {
        return 200 + automation;
    }
    if (run("ai calc '6*7' > /data/answer") ||
        !check("/data/answer", "{\"protocol\":\"scene.ai/1\",\"request_id\":\"cli\","
            "\"ok\":true,\"result\":{\"value\":\"42\"}}\n") ||
        run("echo '{\"protocol\":\"scene.ai/1\",\"request_id\":\"test\",\"action\":\"system.audit\","
            "\"arguments\":{\"id\":\"h\"}}' | ai request > /data/foreign") != 1 ||
        !check("/data/foreign", "{\"protocol\":\"scene.ai/1\",\"request_id\":\"test\","
            "\"ok\":false,\"error\":\"not_found\"}\n") ||
        unlink("/data/answer") || unlink("/data/foreign")) {
        return 200;
    }
    puts("Automation identity, JSON, scopes, retries, preview and private audit verified");
    const int intents = intent_test();
    if (intents) {
        return 400 + intents;
    }
    if (run("ai ask '帮忙计算一下' '6*7' > /data/answer") ||
        !check("/data/answer", "{\"protocol\":\"scene.ai/1\",\"request_id\":\"cli\","
            "\"ok\":true,\"result\":{\"value\":\"42\"}}\n") ||
        run("ai ask 'delete file' /data/answer > /data/reject") != 1 ||
        !check("/data/reject", "{\"protocol\":\"scene.ai/1\",\"request_id\":\"proposal\","
            "\"ok\":false,\"error\":\"unknown_intent\"}\n") ||
        run("ai ask 'duplicate file' /data/answer") != 2 ||
        run("ai ask 'copy' /data/answer /data/new") != 1 ||
        run("ai ask 'open calculator'") != 1 ||
        unlink("/data/answer") || unlink("/data/reject")) {
        return 400;
    }
    puts("Isolated intent classifier, held-out labels, scores, margins and refusal verified");
    const int streams = stream_test();
    if (streams) {
        return 30 + streams;
    }
    puts("Shared archive offsets and concurrent pipe readers and writers verified");
    struct scene_pci_info info;
    if (pci_info(0, &info) != 1 || info.class_code != 6 || info.subclass != 0 ||
            pci_info(UINT64_MAX, &info) != 0 || pci_info(0, 0) != -SCENE_EFAULT ||
            pci_info(0, (void *)(UINT64_MAX - 7U)) != -SCENE_EFAULT ||
            scene_call(SCENE_SYS_PCI_INFO, 0, (uintptr_t)&info, 15, 0) != -SCENE_EINVAL ||
            scene_call(SCENE_SYS_PCI_INFO, 0, (uintptr_t)&info, 16, 1) != -SCENE_EINVAL ||
            run("lspci | upper") || run("lspci extra") != 2) {
        return 8;
    }
    puts("PCI snapshot ABI and lspci verified");
    uint8_t random_byte;
    if (scene_random(&random_byte, 1) != -SCENE_ENODEV) {
        return 9;
    }
    const int available = scene_cpu_available();
    if (!(available & 1) || available > 255 || scene_cpu_affinity() != available ||
        scene_set_affinity(0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_AFFINITY, (UINT64_C(1) << 32) | 1U, 0, 0, 0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_AFFINITY, 1, 1, 0, 0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_CPU, 3, 0, 0, 0) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_CPU, 0, 1, 0, 0) != -SCENE_EINVAL ||
        scene_cpu_affinity() != available || run("cpu 8") != 2 || run("cpu 0 missing") != 127 ||
        run("cpu 0 cpu") || run("cpu 0 /bin/echo pinned | upper > /data/pin") ||
        !check("/data/pin", "PINNED\n") || unlink("/data/pin")) {
        return 24;
    }
    if (available & 2) {
        if (run("cpu 1 cpu | upper > /data/pin") || run("cpu 1 sleep 0.02") ||
            run("cpu 1 /bin/cat /data/pin | cpu 1 cat > /data/pinned") ||
            scene_cpu_affinity() != available) {
            return 25;
        }
        char expected[64] = "CPU 1\nAVAILABLE";
        size_t n = strlen(expected);
        for (unsigned i = 0; i < 8; ++i) {
            if (available & (1 << i)) {
                expected[n++] = ' ';
                expected[n++] = (char)('0' + i);
            }
        }
        memcpy(expected + n, "\nALLOWED 1\n", sizeof("\nALLOWED 1\n"));
        if (!check("/data/pinned", expected) || unlink("/data/pin") || unlink("/data/pinned")) {
            return 26;
        }
    } else if (run("cpu 1") != 2) {
        return 27;
    }
    puts("CPU affinity, spawn inheritance and pinned pipeline verified");
    const char *args[] = {"/bin/echo"};
    if (spawn_io(1, args, 1, 0) != -SCENE_EBADF ||
        spawn_io(1, args, 0, (int)SCENE_FD_MAX) != -SCENE_EBADF) {
        return 9;
    }
    if (run("echo 'hello world'|cat|upper > /data/msg.txt") != 0 ||
        run("echo next >> /data/msg.txt") != 0 ||
        run("cat < /data/msg.txt | wc > /data/wc.txt") != 0 ||
        !check("/data/msg.txt", "HELLO WORLD\nnext\n") ||
        !check("/data/wc.txt", "2 3 17\n") || run("echo ok |") != 2 ||
        run("echo x | missing | cat") != 127 ||
        run("cat </data/none.txt") != 1) {
        return 10;
    }
    puts("Shell multi-stage pipeline and FAT32 redirection verified");
    if (run("mkdir /data/work") || run("mkdir /data/work/sub /data/work/empty") ||
        run("echo note > /data/work/sub/one.txt") ||
        run("cat /data/work/sub/one.txt | upper > /data/work/two.txt") ||
        !check("/data/work/two.txt", "NOTE\n") ||
        run("ls -p /data/work > /data/list.txt") ||
        !check("/data/list.txt", "SUB/\nEMPTY/\nTWO.TXT\n") ||
        run("rmdir /data/work") != 1 || run("rm /data/work/sub") != 1 ||
        run("mkdir /data/WORK") != 1 || run("rm") != 2 ||
        run("rm /data/work/sub/one.txt /data/work/two.txt") ||
        run("rmdir /data/work/sub /data/work/empty /data/work")) {
        return 16;
    }
    puts("Shell mkdir, ls -p, rm and rmdir verified");
    const int64_t start = scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
    if (run("sleep .035") != 0 ||
        scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) - start < 35000000 ||
        run("sleep 0") != 0 || run("sleep -1") != 2 || run("sleep .") != 2 ||
        run("sleep 0.0000000001") != 2 || run("sleep 18446744073.709551616") != 2 ||
        run("sleep 9999999999999999") != 2 || run("sleep 0.001 | wc > /data/nap.txt") != 0 ||
        !check("/data/nap.txt", "0 0 0\n")) {
        return 14;
    }
    puts("Shell sleep deadlines, bounds and pipeline EOF verified");
    if (run("calc -2 + 3 * 1.25 | cat > /data/calc.txt") != 0 ||
        run("calc '-(1.5+2)*3' >> /data/calc.txt") != 0 ||
        run("calc 10/3/2 >> /data/calc.txt") != 0 ||
        run("calc -.0000001 >> /data/calc.txt") != 0 ||
        run("calc .000001 >> /data/calc.txt") != 0 ||
        !check("/data/calc.txt", "1.75\n-10.5\n1.666667\n0\n0.000001\n") ||
        run("calc 1/(2-2)") != 2 || run("calc 1000000000+1") != 2 ||
        run("calc 1 2") != 2 || run("calc (.5") != 2 || run("calc .") != 2 ||
        run("calc 1000000000000000") != 2 || run("calc 1+") != 2 ||
        run("calc (((((((((((((((((((((((((((((((((1)))))))))))))))))))))))))))))))))") != 2) {
        return 15;
    }
    puts("Shell double arithmetic, rounding, errors and pipeline verified");
    const int fd = open("/data/long.txt", SCENE_O_CREAT | SCENE_O_TRUNC | SCENE_O_WRONLY);
    char block[4096];
    memset(block, 'z', sizeof(block));
    if (fd < 0 || write_all(fd, block, sizeof(block)) != 0 ||
        write_all(fd, block, sizeof(block)) != 0 || write_all(fd, "z", 1) != 0 ||
        close(fd) != 0 || run("cat /data/long.txt | upper | wc -c > /data/size.txt") != 0 ||
        !check("/data/size.txt", "8193\n")) {
        return 11;
    }
    if (run("mkdir /data/bak") || run("cp /data/msg.txt /data/long.txt /data/bak") ||
        run("mv /data/bak /data/other") || run("mv /data/other/long.txt /data/copy") ||
        run("cp /data/msg.txt /data/copy") != 1 || run("mv /data/msg.txt /data/COPY") != 1 ||
        run("cp /data/msg.txt /data/MSG.TXT") != 1 || run("cp /data/other /data/f") != 1 ||
        run("cp /bin/echo /data/elf") || run("mv /data/elf /data/other/") ||
        run("cp /data/long.txt /bin/x") != 1 || run("cp") != 2 || run("mv x") != 2 ||
        run("mv /data/other /data/other/loop") != 1 ||
        !check("/data/other/msg.txt", "HELLO WORLD\nnext\n") ||
        !check("/data/msg.txt", "HELLO WORLD\nnext\n")) {
        return 17;
    }
    const int copy = open("/data/copy", SCENE_O_RDONLY);
    if (copy != 3) {
        return 18;
    }
    for (int i = 0; i < 3; ++i) {
        const int64_t n = i < 2 ? 4096 : 1;
        if (read(copy, block, sizeof(block)) != n) {
            return 19;
        }
        for (int64_t j = 0; j < n; ++j) {
            if (block[j] != 'z') {
                return 20;
            }
        }
    }
    char magic[4];
    if (read(copy, block, 1) || close(copy) || open("/data/other/elf", SCENE_O_RDONLY) != 3 ||
        read(3, magic, 4) != 4 || memcmp(magic, "\x7f" "ELF", 4) || close(3) ||
        run("rm /data/other/elf /data/other/msg.txt /data/copy") || run("rmdir /data/other")) {
        return 21;
    }
    puts("Shell cp and mv, binary payloads and collision protection verified");
    if (run("mkdir '/data/课程 笔记'") ||
        run("echo 你好 > '/data/课程 笔记/Résumé.txt'") ||
        run("cp '/data/课程 笔记/RÉSUMÉ.TXT' '/data/课程 笔记/另一份.txt'") ||
        run("mv '/data/课程 笔记/另一份.txt' '/data/星球🚀.txt'") ||
        run("cat '/data/星球🚀.txt' | cat > /data/result") ||
        !check("/data/result", "你好\n") ||
        run("ls '/data/课程 笔记' > /data/list") || !check("/data/list", "Résumé.txt\n") ||
        run("rm '/data/课程 笔记/résumé.txt' /data/星球🚀.txt") ||
        run("rmdir '/data/课程 笔记'")) {
        return 22;
    }
    char command[900] = "echo ok > /data/";
    const size_t start_name = strlen(command);
    for (size_t i = 0; i < 255; ++i) {
        memcpy(command + start_name + 3U * i, "文", 3);
    }
    if (run(command) || !check(command + 10, "ok\n") || unlink(command + 10)) {
        return 23;
    }
    puts("Shell quoted Unicode paths and 765-byte component verified");
    int ends[2];
    if (pipe((int *)UINTPTR_MAX) != -SCENE_EFAULT || pipe(ends) != 0 ||
        ends[0] != 3 || ends[1] != 4 || write(ends[1], block, sizeof(block)) != sizeof(block) ||
        pollfd(ends[1]) != 0 || pollfd(ends[0]) != SCENE_POLL_READ ||
        read(ends[0], (void *)UINTPTR_MAX, 1) != -SCENE_EFAULT ||
        read(ends[0], block, 1) != 1 || block[0] != 'z' ||
        close(ends[0]) != 0 || write(ends[1], "a", 1) != -SCENE_EPIPE ||
        close(ends[1]) != 0 || pipe(ends) != 0 || close(ends[1]) != 0 ||
        read(ends[0], block, 1) != 0 || close(ends[0]) != 0) {
        return 12;
    }
    puts("Pipe EOF, broken pipe, backpressure and descriptor cleanup verified");
    if (!interactive()) {
        return 13;
    }
    puts("Interactive shell command stream verified");
    return 0;
}
