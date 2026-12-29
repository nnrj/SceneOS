#include <scene.h>
#include <string.h>
#include "../desktop/exit.h"

static int console(int recovery) {
    const char *args[] = {"/bin/sh"};
    if (recovery) {
        puts("Desktop display lost, switching to COM1");
    }
    puts("SceneOS serial console    help for commands    exit to restart shell");
    for (;;) {
        struct scene_exit_status status;
        const int64_t shell = spawn(1, args);
        if (recovery && shell == -SCENE_ENODEV) {
            puts("No console input available");
            return 0;
        }
        if (shell <= 0 || waitpid((uint64_t)shell, &status) != shell) {
            return 6;
        }
        puts(status.fault == 0 ? "Console shell exited" : "Console shell fault");
    }
}

static int run(int argc, char **argv) {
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
            return console(0);
        }
        return strcmp(argv[1], "idle") == 0 ? 0 : 1;
    }
#if defined(SCENEOS_NETWORK_SELF_TEST)
    const char *test[] = {"/bin/net_test"};
    const int64_t client = spawn(1, test);
    const int code = client > 0 && waitpid((uint64_t)client, &status) == client &&
        !status.fault ? status.code : 103;
    const int64_t server = service_pid(SCENE_SERVICE_NETWORK);
    struct scene_request stop = {.size = 4, .bytes = {'S','T','O','P'}};
    const uint64_t now = (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
    if (server < 0 || request_call((uint64_t)server, &stop, now + UINT64_C(2000000000)) != 4) {
        return 104;
    }
    return code;
#endif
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
#if defined(SCENEOS_FILES_SELF_TEST) || defined(SCENEOS_PACKAGE_SELF_TEST) || defined(SCENEOS_TOOLCHAIN_SELF_TEST)
#if defined(SCENEOS_TOOLCHAIN_SELF_TEST)
    const char *test[] = {"/bin/toolchain_test"};
#elif defined(SCENEOS_PACKAGE_SELF_TEST)
    const char *test[] = {"/bin/package_test"};
#else
    const char *test[] = {"/bin/files"};
#endif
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
    if (!status.fault && status.code == DESKTOP_DISPLAY_LOST) {
        return console(1);
    }
    if (status.fault != 0 || status.code != 0) {
        puts("Desktop process failed");
        return 5;
    }
    return 0;
}

int main(int argc, char **argv) {
    const int result = run(argc, argv);
    if (getpid() == service_pid(SCENE_SERVICE_INIT)) {
        const int64_t aid = service_pid(SCENE_SERVICE_AUTOMATION);
        struct scene_request r = {.size = 4, .bytes = {'S','T','O','P'}};
        const uint64_t now = (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
        if (aid <= 0 || request_call((uint64_t)aid, &r, now + UINT64_C(2000000000)) != 4) {
            return 105;
        }
    }
    return result;
}
