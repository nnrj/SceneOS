#include <scene.h>

#define SECOND UINT64_C(1000000000)

/* Decimal seconds, at most nine fractional digits. Reject overflow before
 * multiplying and keep the absolute deadline below the forever sentinel. */
static int duration(const char *p, uint64_t *ns) {
    uint64_t seconds = 0;
    uint64_t fraction = 0;
    uint64_t scale = SECOND;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
        const unsigned digit = (unsigned)(*p++ - '0');
        if (seconds > (UINT64_MAX / SECOND - digit) / 10U) {
            return 0;
        }
        seconds = seconds * 10U + digit;
        digits = 1;
    }
    if (*p == '.') {
        ++p;
        while (*p >= '0' && *p <= '9' && scale > 1) {
            scale /= 10U;
            fraction += scale * (unsigned)(*p++ - '0');
            digits = 1;
        }
    }
    if (!digits || *p || fraction > UINT64_MAX - seconds * SECOND) {
        return 0;
    }
    *ns = seconds * SECOND + fraction;
    return 1;
}

int main(int argc, char **argv) {
    uint64_t delay;
    const uint64_t start = (uint64_t)scene_call(SCENE_SYS_CLOCK_NS, 0, 0, 0, 0);
    if (argc != 2 || !duration(argv[1], &delay) || delay >= UINT64_MAX - start) {
        static const char usage[] = "Usage  sleep SECONDS (up to 9 decimal places)\n";
        (void)write_all(2, usage, sizeof(usage) - 1U);
        return 2;
    }
    return sleep_until(start + delay) == 0 ? 0 : 1;
}
