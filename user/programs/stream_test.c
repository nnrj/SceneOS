#include <scene.h>
#include <string.h>

enum { PEERS = 8, ROUNDS = 64, BATCH = 8 };
struct record {
    uint32_t index;
    uint32_t check;
    uint32_t writer;
    uint32_t round;
};
_Static_assert(sizeof(struct record) * BATCH == SCENE_MESSAGE_MAX, "Unexpected batch size");

static uint64_t deadline(void) {
    return (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) + UINT64_C(5000000000);
}

static int pin(unsigned index) {
    const int available = scene_cpu_available();
    if (available <= 0) {
        return -1;
    }
    unsigned bits = (unsigned)available;
    while (index--) {
        bits &= bits - 1U;
        if (!bits) {
            bits = (unsigned)available;
        }
    }
    const unsigned one = bits & (0U - bits);
    return scene_set_affinity(one) || scene_cpu_index() != __builtin_ctz(one);
}

static int producer(unsigned index, uint64_t parent) {
    for (unsigned i = 0; i < ROUNDS; ++i) {
        if (i == ROUNDS / 2U) {
            struct scene_message resume;
            if (send_message(parent, "f", 1, deadline()) != 1 ||
                receive_message(&resume, deadline()) != 1 || resume.sender != parent ||
                resume.bytes[0] != 'g') {
                return 9;
            }
        }
        struct record record = {.writer = index, .round = i};
        if (read(0, &record, 8) != 8 || record.check != ~record.index ||
            write(1, &record, sizeof(record)) != sizeof(record)) {
            return 1;
        }
    }
    return 0;
}

static int consumer(uint64_t parent) {
    for (unsigned i = 0; i < ROUNDS / BATCH; ++i) {
        struct record records[BATCH];
        for (unsigned j = 0; j < BATCH; ++j) {
            if (read(0, &records[j], sizeof(records[j])) != sizeof(records[j])) {
                return 2;
            }
        }
        if (send_message(parent, records, sizeof(records), deadline()) != sizeof(records)) {
            return 3;
        }
    }
    return 0;
}

int stream_peer(int argc, char **argv) {
    if (argc != 3 || argv[2][0] < '0' || argv[2][0] > '7' || argv[2][1]) {
        return 4;
    }
    const unsigned index = (unsigned)(argv[2][0] - '0');
    struct scene_message token;
    const uint64_t parent = (uint64_t)getppid();
    if (pin(index) || receive_message(&token, deadline()) != 1 ||
        token.sender != parent || token.bytes[0] != 'g') {
        return 5;
    }
    if (!strcmp(argv[1], "writer")) {
        return producer(index, parent);
    }
    if (!strcmp(argv[1], "reader")) {
        return consumer(parent);
    }
    if (send_message(parent, "r", 1, deadline()) != 1) {
        return 6;
    }
    char byte;
    if (!strcmp(argv[1], "eof")) {
        return read(0, &byte, 1) == 0 && pollfd(0) == SCENE_POLL_HUP ? 0 : 7;
    }
    return write(1, "x", 1) == -SCENE_EPIPE && pollfd(1) == SCENE_POLL_HUP ? 0 : 8;
}

static int64_t start(const char *role, unsigned index, int in, int out) {
    const char digit[] = {(char)('0' + index), 0};
    const char *args[] = {"/bin/commands", role, digit};
    return spawn_io(3, args, in, out);
}

static int join(uint64_t pid) {
    struct scene_exit_status status;
    return waitpid(pid, &status) == (int64_t)pid && !status.fault && !status.code;
}

static int ended(int writer) {
    int ends[2];
    static const char full[4096];
    if (pipe(ends) || (writer && write(ends[1], full, sizeof(full)) != sizeof(full))) {
        return 0;
    }
    const int64_t child = writer ? start("epipe", 1, 0, ends[1]) :
        start("eof", 1, ends[0], 1);
    struct scene_message message;
    if (child <= 0 || close(ends[writer]) ||
        send_message((uint64_t)child, "g", 1, deadline()) != 1 ||
        receive_message(&message, deadline()) != 1 || message.sender != (uint64_t)child ||
        sleep_until((uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0) + 30000000U) ||
        close(ends[!writer])) {
        return 0;
    }
    return join((uint64_t)child);
}

static int wraparound(void) {
    int ends[2];
    uint8_t bytes[4096], result[4096];
    for (unsigned i = 0; i < sizeof(bytes); ++i) {
        bytes[i] = (uint8_t)(i * 19U);
    }
    /* Start near the end so both halves of the wrapped transfer matter.
     * A rejected copy must release the reservation and preserve the data. */
    return !pipe(ends) && write(ends[1], bytes, 3001) == 3001 &&
        read(ends[0], result, 3001) == 3001 && !memcmp(bytes, result, 3001) &&
        write(ends[1], (const void *)UINTPTR_MAX, 4096) == -SCENE_EFAULT &&
        write(ends[1], bytes, sizeof(bytes)) == sizeof(bytes) &&
        read(ends[0], (void *)UINTPTR_MAX, 4096) == -SCENE_EFAULT &&
        pollfd(ends[1]) == 0 && !close(ends[1]) &&
        pollfd(ends[0]) == (SCENE_POLL_READ | SCENE_POLL_HUP) &&
        read(ends[0], result, sizeof(result)) == sizeof(result) &&
        !memcmp(bytes, result, sizeof(bytes)) && !read(ends[0], result, 1) && !close(ends[0]);
}

int stream_test(void) {
    int ends[2];
    uint64_t writers[PEERS], readers[PEERS];
    const int source = open("/share/offsets.bin", SCENE_O_RDONLY);
    if (source != 3 || dup2(source, 8) != 8 ||
        read(8, (void *)UINTPTR_MAX, 8) != -SCENE_EFAULT ||
        lseek(source, 0, SCENE_SEEK_CUR) || pipe(ends) ||
        write(ends[1], (const void *)UINTPTR_MAX, 8) != -SCENE_EFAULT || pollfd(ends[0])) {
        return 1;
    }
    for (unsigned i = 0; i < PEERS; ++i) {
        const int64_t writer = start("writer", i, source, ends[1]);
        const int64_t reader = start("reader", i, ends[0], 1);
        if (reader <= 0 || writer <= 0) {
            return 2;
        }
        writers[i] = (uint64_t)writer;
        readers[i] = (uint64_t)reader;
    }
    for (unsigned i = 0; i < PEERS; ++i) {
        if (send_message(writers[i], "g", 1, deadline()) != 1) {
            return 3;
        }
    }
    for (unsigned i = 0; i < PEERS; ++i) {
        struct scene_message ready;
        if (receive_message(&ready, deadline()) != 1 || ready.bytes[0] != 'f') {
            return 4;
        }
    }
    if (lseek(8, 0, SCENE_SEEK_CUR) != 2048 || pollfd(ends[1]) ||
        read(ends[0], (void *)UINTPTR_MAX, 16) != -SCENE_EFAULT ||
        pollfd(ends[1]) || close(ends[0]) || close(ends[1])) {
        return 5;
    }
    for (unsigned i = 0; i < PEERS; ++i) {
        if (send_message(writers[i], "g", 1, deadline()) != 1 ||
            send_message(readers[i], "g", 1, deadline()) != 1) {
            return 6;
        }
    }
    unsigned char offsets[PEERS * ROUNDS] = {0};
    unsigned char rounds[PEERS][ROUNDS] = {0};
    for (unsigned i = 0; i < PEERS * ROUNDS / BATCH; ++i) {
        struct scene_message message;
        struct record records[BATCH];
        if (receive_message(&message, deadline()) != sizeof(records)) {
            return 7;
        }
        memcpy(records, message.bytes, sizeof(records));
        for (unsigned j = 0; j < BATCH; ++j) {
            const struct record *r = &records[j];
            if (r->writer >= PEERS || r->round >= ROUNDS || r->index >= PEERS * ROUNDS ||
                r->check != ~r->index || offsets[r->index]++ || rounds[r->writer][r->round]++) {
                return 8;
            }
        }
    }
    for (unsigned i = 0; i < PEERS; ++i) {
        if (!join(writers[i]) || !join(readers[i])) {
            return 9;
        }
    }
    uint64_t extra;
    if (lseek(8, 0, SCENE_SEEK_CUR) != PEERS * ROUNDS * 8 || read(source, &extra, 8) ||
        close(source) || close(8) || !ended(1) || !ended(0) || !wraparound()) {
        return 10;
    }
    return 0;
}
