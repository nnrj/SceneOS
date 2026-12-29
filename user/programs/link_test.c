#include <scene.h>
#include <string.h>

static int probe(const char *path, const char *mode, int code, unsigned error, const char *bytes) {
    int ends[2];
    const char *args[] = {path, mode};
    if (pipe(ends)) {
        return 1;
    }
    const int64_t pid = spawn_io(2, args, 0, ends[1]);
    close(ends[1]);
    struct scene_exit_status status;
    if (pid <= 0 || waitpid((uint64_t)pid, &status) != pid) {
        close(ends[0]);
        return 2;
    }
    char output[32];
    const int64_t length = read(ends[0], output, sizeof(output));
    close(ends[0]);
    if (length != (int64_t)strlen(bytes) || memcmp(output, bytes, strlen(bytes))) {
        return 3;
    }
    if (error) {
        return status.fault == 15 && (status.error & 23U) == error && status.address ? 0 : 4;
    }
    return status.fault || status.code != code ? 5 : 0;
}

int link_test(void) {
    if (scene_call(SCENE_SYS_LINK, SCENE_LINK_FINISH, 0, 0, 0) != -SCENE_EACCES) {
        return 1;
    }
    int result = probe("/bin/link_probe", "run", 42, 0, "DLPMpld");
    if (result) {
        return 10 + result;
    }
    if (probe("/bin/link_probe", "text", 0, 7, "DLPM") ||
        probe("/bin/link_probe", "relro", 0, 7, "DLPM") ||
        probe("/bin/link_probe", "nx", 0, 21, "DLPM")) {
        return 2;
    }
    const char *bad[] = {"/bin/ld-scene", "/bin/ld_missing", "/bin/bad_symbol",
        "/bin/bad_rela", "/bin/bad_target", "/bin/bad_name", "/bin/bad_stack",
        "/bin/bad_soname", "/bin/bad_tls", "/bin/bad_hash"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        if (probe(bad[i], "run", 126, 0, "")) {
            return 20 + (int)i;
        }
    }
    if (chdir("/bin") || probe("./link_probe", "run", 42, 0, "DLPMpld") || chdir("/")) {
        return 3;
    }
    return 0;
}
