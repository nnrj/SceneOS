#include <scene.h>
#include <string.h>

static int command(const char *line, int code, const char *expected) {
    const char *args[] = {"/bin/sh", "-c", line};
    int ends[2];
    if (pipe(ends)) {
        return 0;
    }
    const int64_t pid = spawn_io(3, args, 0, ends[1]);
    close(ends[1]);
    char output[512];
    size_t used = 0;
    while (used < sizeof(output) - 1) {
        const int64_t n = read(ends[0], output + used, sizeof(output) - 1 - used);
        if (n <= 0) {
            break;
        }
        used += (size_t)n;
    }
    close(ends[0]);
    output[used] = 0;
    struct scene_exit_status s;
    if (pid <= 0 || waitpid((uint64_t)pid, &s) != pid || s.fault || s.code != code ||
        strcmp(output, expected)) {
        puts(line);
        puts(output);
        return 0;
    }
    return 1;
}

#define CHECK(line, code, expected) do { if (!command(line, code, expected)) return __LINE__; } while (0)
#define DEPS(source, version) source " scene-units@2\nsystem scene-c@1\nsystem scene-arithmetic@1\nunits " version "\n"

/* Use real pipe backpressure to stop pkg deps in the middle of linking:
 * only the first report's "user" fits. It has already opened and read the
 * runtime. No guest-only hooks or assumptions about relative CPU speeds. */
static int change_during_load(int dependency) {
    const char *args[] = {"/bin/pkg", "deps", "units"};
    char fill[4096] = {0};
    int ends[2];
    if (pipe(ends) || write_all(ends[1], fill, sizeof(fill) - 4)) return 0;
    const int64_t pid = spawn_io(3, args, 0, ends[1]);
    if (pid <= 0) return 0;
    const int64_t deadline = scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) + 5000000000;
    while ((unsigned)pollfd(ends[1]) & SCENE_POLL_WRITE) {
        if (scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) >= deadline) return 0;
        scene_call(SCENE_SYS_YIELD, 0, 0, 0, 0);
    }
    /* POLL_WRITE may also clear during a reservation. Confirm the
     * committed report below and force a real, byte-preserving rewrite. */
    const char *path = dependency ? "/data/Packages/scene-units@2/00000001.SPK" : "/data/noise";
    const int fd = open(path, dependency ? SCENE_O_WRONLY :
        SCENE_O_WRONLY | SCENE_O_EXCL | SCENE_O_CREAT);
    if (fd < 0 || write(fd, "S", 1) != 1 || close(fd) || (!dependency && unlink(path))) return 0;
    if (close(ends[1]) || read(ends[0], fill, sizeof(fill)) != sizeof(fill) ||
        memcmp(fill + sizeof(fill) - 4, "user", 4)) return 0;
    char tail[256];
    size_t used = 0;
    while (used < sizeof(tail) - 1) {
        const int64_t n = read(ends[0], tail + used, sizeof(tail) - 1 - used);
        if (n < 0) return 0;
        if (!n) break;
        used += (size_t)n;
    }
    tail[used] = 0;
    struct scene_exit_status s;
    const char *expected = " scene-units@2\nsystem scene-c@1\nsystem scene-arithmetic@1\n";
    if (close(ends[0]) || waitpid((uint64_t)pid, &s) != pid || s.fault ||
        s.code != (dependency ? 126 : 0)) return 0;
    return dependency ? !strcmp(tail, expected) : !strcmp(tail, &DEPS("user", "6")[4]);
}

int main(void) {
    struct scene_stat info;
    if (!stat("/data/Packages/units/00000001.SPK", &info)) {
        CHECK("rm /data/PENDING.PKG", 0, "");
        CHECK("pkg run units 1 mi m", 0, "1609.344\n");
        CHECK("pkg run units 32 f c", 2, "");
        CHECK("pkg versions units", 0, "units 1\nunits 2\nunits 3\nunits 4\nunits 5\nunits 6\n");
        CHECK("pkg run units=2 100 c f", 0, "212\n");
        CHECK("pkg run units 32 f c", 2, "");
        CHECK("pkg rollback units", 0, "units 6\n");
        CHECK("pkg deps units", 0, DEPS("user", "6"));
        CHECK("pkg run units 32 f c | cat", 0, "0\n");
        CHECK("pkg run units -40 c f", 0, "-40\n");
        CHECK("pkg list", 0, "units 6\nscene-units@1 1\nscene-units@2 1\n");
        puts("Recovered package history, rollback and incompatible ABI majors verified");
        return 0;
    }
    CHECK("pkg list", 0, "");
    CHECK("pkg run ../bin", 126, "");
    CHECK("pkg check /share/units1.spk", 0,
        "lib scene-units@1\nsystem scene-c@1\nsystem scene-arithmetic@1\nunits 1\n");
    CHECK("pkg list", 0, "");
    CHECK("pkg install /share/units1.spk", 0, "units 1\n");
    CHECK("pkg rollback units", 126, "");
    CHECK("pkg run units 2 mi km", 0, "3.218688\n");
    CHECK("pkg run units 32 f c", 2, "");
    CHECK("pkg install /share/units2.spk", 0, "units 2\n");
    CHECK("pkg deps units", 0, DEPS("store", "2"));
    CHECK("pkg run units 212 f c", 0, "100\n");
    CHECK("pkg rollback units", 0, "units 1\n");
    CHECK("pkg run units 212 f c", 2, "");
    CHECK("pkg use units 2", 0, "units 2\n");
    CHECK("pkg install /share/damaged.spk", 126, "");
    CHECK("pkg install /share/units1.spk", 126, "");
    CHECK("pkg install /share/shared.spk", 126, "");
    CHECK("pkg install /share/wrong.spk", 126, "");
    CHECK("pkg run units 100 c f", 0, "212\n");
    puts("Package transactions, rejected upgrades and private runtimes verified");
    CHECK("pkg install /share/runtime1.spk", 0, "scene-units@1 1\n");
    CHECK("pkg install /share/runtime2.spk", 0, "scene-units@2 1\n");
    CHECK("pkg run scene-units@2", 126, "");
    CHECK("pkg install /share/shared.spk", 0, "units 3\n");
    CHECK("pkg deps units", 0, DEPS("user", "3"));
    CHECK("pkg run units 1 lb kg", 0, "0.453592\n");
    CHECK("pkg install /share/bound.spk", 0, "units 4\n");
    CHECK("pkg deps units", 0, DEPS("store", "4"));
    CHECK("pkg install /share/prefer.spk", 0, "units 5\n");
    CHECK("pkg deps units", 0, DEPS("lib", "5"));
    CHECK("pkg install /share/user.spk", 0, "units 6\n");
    CHECK("pkg deps units", 0, DEPS("user", "6"));
    if (!change_during_load(0) || !change_during_load(1)) return __LINE__;
    puts("Concurrent unrelated changes accepted and consulted runtime rewrites rejected");
    CHECK("pkg install /share/nofall.spk", 126, "");
    CHECK("pkg use units 7", 126, "");
    CHECK("pkg use units 1", 0, "units 1\n");
    CHECK("pkg run units 2 ft m | cat", 0, "0.6096\n");
    CHECK("pkg list", 0, "units 1\nscene-units@1 1\nscene-units@2 1\n");
    CHECK("cp /data/Packages/units/00000004.SPK /data/PENDING.PKG", 0, "");
    puts("Manifest binding and lib, store, user and system search order verified");
    return 0;
}
