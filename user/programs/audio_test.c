#include <scene.h>
#include <string.h>

static uint64_t now(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
}

static uint64_t deadline(void) {
    return now() + UINT64_C(5000000000);
}

static int join(int64_t pid, int code, unsigned fault) {
    struct scene_exit_status status;
    return pid > 0 && waitpid((uint64_t)pid, &status) == pid && status.fault == fault &&
        (fault || status.code == code);
}

static int64_t start(const char *mode) {
    const char *args[] = {"/bin/audio_test", mode};
    return spawn(2, args);
}

static int64_t play(const char *path) {
    const char *args[] = {"/bin/play", path};
    return spawn(2, args);
}

static int send(int64_t pid, const char *data) {
    return send_message((uint64_t)pid, data, 1, deadline()) == 1;
}

static int receive(int64_t pid) {
    struct scene_message m;
    return receive_message(&m, deadline()) == 1 && m.sender == (uint64_t)pid &&
        m.bytes[0] == 'x';
}

/* Static, non-musical channel test levels. One channel clips at each rail
 * only while two independent clients overlap. The last period is partial. */
static int producer(int secondary) {
    int16_t samples[2048];
    const uint64_t begin = now();
    for (int period = 0; period < 50; ++period) {
        const unsigned n = period == 49 ? 331U : 1024U;
        for (unsigned i = 0; i < n; ++i) {
            samples[2 * i] = secondary ? 24000 : 22000;
            samples[2 * i + 1] = secondary ? -22000 : -25000;
        }
        if (audio_write(samples, n) != (int)n) {
            return 20;
        }
        memset(samples, 0, sizeof(samples));
    }
    if (now() - begin < UINT64_C(450000000) || audio_drain() ||
        now() - begin < UINT64_C(850000000)) {
        return 21;
    }
    return 0;
}

static int child(const char *mode) {
    if (audio_close() != -SCENE_EBADF) {
        return 16;
    }
    if (!strcmp(mode, "busy")) {
        return audio_open() == -SCENE_EBUSY ? 0 : 17;
    }
    if (audio_open()) {
        return 18;
    }
    if (!strcmp(mode, "fault")) {
        __builtin_trap();
    }
    if (!send(getppid(), "x") || !receive(getppid())) {
        return 19;
    }
    return !strcmp(mode, "mix") ? producer(1) : 0;
}

static int pipe_wav(void) {
    const char *reader[] = {"/bin/play", "-"};
    const char *writer[] = {"/bin/cat", "/share/stereo.wav"};
    int ends[2];
    if (pipe(ends)) {
        return 0;
    }
    const int64_t sink = spawn_io(2, reader, ends[0], 1);
    const int64_t source = spawn_io(2, writer, 0, ends[1]);
    return !close(ends[0]) && !close(ends[1]) && join(source, 0, 0) && join(sink, 0, 0);
}

int main(int argc, char **argv) {
    if (argc == 2) {
        return child(argv[1]);
    }
    int16_t block[2048] = {0};
    if (audio_write(block, 1) != -SCENE_EBADF || audio_open() || audio_open() != -SCENE_EBUSY ||
        audio_write(0, 1) != -SCENE_EFAULT || audio_write(block, 1025) != -SCENE_EINVAL ||
        audio_write(block, 0) != -SCENE_EINVAL || audio_volume(101) != -SCENE_EINVAL ||
        scene_call(SCENE_SYS_AUDIO, SCENE_AUDIO_CLOSE, 0, 0, 1) != -SCENE_EINVAL ||
        audio_volume(0) || audio_drain() || !join(start("fault"), 0, 7)) {
        return 10;
    }
    int64_t peers[7];
    for (unsigned i = 0; i < 7; ++i) {
        peers[i] = start("hold");
        if (peers[i] <= 0 || !receive(peers[i])) {
            return 11;
        }
    }
    if (!join(start("busy"), 0, 0)) {
        return 12;
    }
    for (unsigned i = 0; i < 7; ++i) {
        if (!send(peers[i], "x") || !join(peers[i], 0, 0)) {
            return 13;
        }
    }
    puts("Audio ownership, capacity and fault cleanup verified");
    const int64_t other = start("mix");
    if (other <= 0 || !receive(other) || audio_volume(50) || !send(other, "x") ||
        producer(0) || !join(other, 0, 0)) {
        return 14;
    }
    for (unsigned i = 0; i < 1024; ++i) {
        block[2 * i] = 12000;
        block[2 * i + 1] = -4000;
    }
    if (audio_write(block, 753) != 753 || audio_drain() || audio_close() ||
        audio_close() != -SCENE_EBADF || audio_open() || audio_close()) {
        return 15;
    }
    puts("Audio blocking producers and partial drain verified");
    if (!join(play("/share/bad.wav"), 3, 0) || !join(play("/share/short.wav"), 5, 0) ||
        !join(play("/share/mono.wav"), 0, 0) ||
        sleep_until(now() + UINT64_C(750000000)) || !pipe_wav()) {
        return 22;
    }
    puts("Audio WAV file, pipe and idle restart verified");
    return 0;
}
