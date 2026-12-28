#include <scene.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 1 || strcmp(argv[0], "/bin/init") != 0 || argv[1] != 0 || getppid() != 0) {
        return 1;
    }
    puts("ELF64 entry: /bin/init");
    const char *args[] = {"/bin/echo", "SceneOS", "user program", "launched by init"};
    const int64_t pid = spawn(sizeof(args) / sizeof(args[0]), args);
    if (pid <= 0) {
        return 2;
    }
    struct scene_exit_status status;
    if (waitpid((uint64_t)pid, &status) != pid || status.fault != 0 || status.code != 0) {
        return 3;
    }
    puts("Init waited for /bin/echo");
#if defined(SCENEOS_SHELL_SELF_TEST)
    const char *commands[] = {"/bin/commands"};
    const int64_t shell = spawn(1, commands);
    if (shell <= 0 || waitpid((uint64_t)shell, &status) != shell || status.fault != 0) {
        return 101;
    }
    return status.code;
#endif
#if defined(SCENEOS_FILES_SELF_TEST)
    const char *test[] = {"/bin/files"};
    const int64_t files = spawn(1, test);
    if (files <= 0 || waitpid((uint64_t)files, &status) != files || status.fault != 0) {
        return 100;
    }
    return status.code;
#endif
    const char *gui[] = {"/bin/desktop"};
    const int64_t desktop = spawn(1, gui);
    if (desktop <= 0 || waitpid((uint64_t)desktop, &status) != desktop) {
        return 4;
    }
    if (status.fault != 0 || status.code != 0) {
        puts("Desktop process failed");
        return 5;
    }
    return 0;
}
