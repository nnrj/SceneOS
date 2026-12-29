#include <scene.h>
#include <string.h>

struct format {
    unsigned channels, rate;
    uint32_t bytes;
};

static uint16_t u16(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t u32(const uint8_t *p) {
    return u16(p) | ((uint32_t)u16(p + 2) << 16);
}

static int take(int fd, void *data, size_t bytes) {
    uint8_t *p = data;
    while (bytes) {
        const int64_t n = read(fd, p, bytes);
        if (n <= 0) {
            return -1;
        }
        bytes -= (size_t)n;
        p += n;
    }
    return 0;
}

/* Pipes have no offsets. Walk RIFF chunks without seeking or allocating
 * from untrusted lengths. The first PCM data chunk is the playback unit. */
static int parse(int fd, struct format *fmt) {
    uint8_t header[16], skip[1024];
    if (take(fd, header, 12) || memcmp(header, "RIFF", 4) || memcmp(header + 8, "WAVE", 4) ||
        u32(header + 4) < 4) {
        return -1;
    }
    uint32_t left = u32(header + 4) - 4;
    while (left >= 8 && !take(fd, header, 8)) {
        left -= 8;
        uint32_t size = u32(header + 4);
        if (size > left || (size & 1U) > left - size) {
            return -1;
        }
        if (!memcmp(header, "data", 4)) {
            fmt->bytes = size;
            return fmt->channels && size && size % (fmt->channels * 2) == 0 ? 0 : -1;
        }
        size += size & 1U;
        left -= size;
        if (!memcmp(header, "fmt ", 4)) {
            if (fmt->channels || u32(header + 4) < 16 || take(fd, header, 16)) {
                return -1;
            }
            fmt->channels = u16(header + 2);
            fmt->rate = u32(header + 4);
            if (u16(header) != 1 || (fmt->channels != 1 && fmt->channels != 2) ||
                fmt->rate < 8000 || fmt->rate > 96000 || u16(header + 14) != 16 ||
                u16(header + 12) != fmt->channels * 2 ||
                u32(header + 8) != fmt->rate * fmt->channels * 2) {
                return -1;
            }
            size -= 16;
        }
        while (size) {
            const unsigned n = size > sizeof(skip) ? sizeof(skip) : size;
            if (take(fd, skip, n)) {
                return -1;
            }
            size -= n;
        }
    }
    return -1;
}

struct converter {
    unsigned phase, count;
    int16_t previous[2], samples[2 * SCENE_AUDIO_MAX_FRAMES];
};

/* Carry the fractional source position across both read and write boundaries.
 * All weights are nonnegative and sum to 48000, even at the last sample. */
static int interval(struct converter *c, const int16_t *next, unsigned rate) {
    while (c->phase < SCENE_AUDIO_RATE) {
        for (unsigned i = 0; i < 2; ++i) {
            const int32_t value = c->previous[i] * (int32_t)(SCENE_AUDIO_RATE - c->phase) +
                next[i] * (int32_t)c->phase;
            c->samples[2 * c->count + i] = (int16_t)(value / (int32_t)SCENE_AUDIO_RATE);
        }
        if (++c->count == SCENE_AUDIO_MAX_FRAMES) {
            if (audio_write(c->samples, c->count) != (int)c->count) {
                return -1;
            }
            c->count = 0;
        }
        c->phase += rate;
    }
    c->phase -= SCENE_AUDIO_RATE;
    c->previous[0] = next[0];
    c->previous[1] = next[1];
    return 0;
}

static int stream(int fd, struct format fmt) {
    struct converter c = {0};
    int16_t input[2048];
    int first = 1;
    while (fmt.bytes) {
        const unsigned n = fmt.bytes < sizeof(input) ? fmt.bytes : sizeof(input);
        if (take(fd, input, n)) {
            return -1;
        }
        for (unsigned i = 0; i < n / 2; i += fmt.channels) {
            const int16_t pair[] = {input[i], input[i + fmt.channels - 1]};
            if (first) {
                memcpy(c.previous, pair, sizeof(pair));
                first = 0;
            } else if (interval(&c, pair, fmt.rate)) {
                return -1;
            }
        }
        fmt.bytes -= n;
    }
    if (interval(&c, c.previous, fmt.rate) ||
        (c.count && audio_write(c.samples, c.count) != (int)c.count)) {
        return -1;
    }
    return audio_drain();
}

int main(int argc, char **argv) {
    if (argc != 2) {
        puts("usage  play file.wav   or   cat file.wav | play -");
        return 1;
    }
    const int fd = strcmp(argv[1], "-") ? open(argv[1], SCENE_O_RDONLY) : 0;
    struct format fmt = {0};
    int result = 0;
    if (fd < 0) {
        puts("play  cannot open input");
        return 2;
    }
    if (parse(fd, &fmt)) {
        puts("play  expected 16-bit PCM WAV, mono or stereo, 8000-96000 Hz");
        result = 3;
    } else if (audio_open()) {
        puts("play  output unavailable or busy");
        result = 4;
    } else {
        const int failed = stream(fd, fmt);
        if (audio_close() || failed) {
            puts("play  truncated audio or playback failure");
            result = 5;
        }
    }
    if (fd) {
        (void)close(fd);
    }
    return result;
}
