#include <scene.h>
#include <string.h>

static int console(void) {
    const char *args[] = {"/bin/sh"};
    puts("SceneOS serial console    help for commands    exit to restart shell");
    for (;;) {
        struct scene_exit_status status;
        const int64_t shell = spawn(1, args);
        if (shell <= 0 || waitpid((uint64_t)shell, &status) != shell) {
            return 6;
        }
        puts(status.fault == 0 ? "Console shell exited" : "Console shell fault");
    }
}

int main(int argc, char **argv) {
    if ((argc != 1 && argc != 2) || strcmp(argv[0], "/bin/init") != 0 ||
        argv[argc] != 0 || getppid() != 0) {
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
    if (argc == 2) {
        if (strcmp(argv[1], "console") == 0) {
            return console();
        }
        return strcmp(argv[1], "idle") == 0 ? 0 : 1;
    }
#if defined(SCENEOS_AUDIO_SELF_TEST)
    const char *test[] = {"/bin/audio_test"};
    const int64_t audio = spawn(1, test);
    if (audio <= 0 || waitpid((uint64_t)audio, &status) != audio || status.fault != 0) {
        return 102;
    }
    return status.code;
#endif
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
