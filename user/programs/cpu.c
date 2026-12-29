#include <scene.h>
#include <string.h>

/* The current ABI numbers the eight logical CPUs from 0 through 7. */
static int print_mask(const char *label, unsigned mask) {
    char list[17];
    size_t n = 0;
    for (unsigned i = 0; i < 8; ++i) {
        if (mask & (1U << i)) {
            list[n++] = ' ';
            list[n++] = (char)('0' + i);
        }
    }
    list[n] = 0;
    return write_all(1, label, strlen(label)) || puts(list);
}

static int execute(size_t count, char **argv) {
    const char *args[SCENE_ARG_MAX];
    char path[SCENE_PATH_CAP];
    if (!count || count > SCENE_ARG_MAX || !argv[0][0]) {
        return 2;
    }
    for (size_t i = 0; i < count; ++i) {
        args[i] = argv[i];
    }
    size_t n = 0;
    while (argv[0][n] && argv[0][n] != '/') {
        ++n;
    }
    if (!argv[0][n]) {
        if (n + 6U > sizeof(path)) {
            return 2;
        }
        memcpy(path, "/bin/", 5);
        memcpy(path + 5, argv[0], n + 1U);
        args[0] = path;
    }
    const int64_t pid = spawn_io(count, args, 0, 1);
    if (pid <= 0) {
        puts("cpu: cannot launch command");
        return 127;
    }
    struct scene_exit_status status;
    return waitpid((uint64_t)pid, &status) == pid && !status.fault ? status.code : 1;
}

int main(int argc, char **argv) {
    if (argc > 1) {
        if (argv[1][0] < '0' || argv[1][0] > '7' || argv[1][1] ||
            scene_set_affinity(1U << (argv[1][0] - '0'))) {
            puts("usage  cpu [online-index [program args...]]");
            return 2;
        }
        if (argc > 2) {
            return execute((size_t)argc - 2U, argv + 2);
        }
    }
    const int cpu = scene_cpu_index();
    const int available = scene_cpu_available();
    const int allowed = scene_cpu_affinity();
    if (cpu < 0 || cpu >= 8 || available <= 0 || allowed <= 0 ||
        !(allowed & (1 << cpu)) || (allowed & ~available)) {
        puts("cpu: inconsistent CPU information");
        return 1;
    }
    return print_mask("CPU", 1U << cpu) ||
        print_mask("Available", (unsigned)available) || print_mask("Allowed", (unsigned)allowed);
}
