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
    return 0;
}
