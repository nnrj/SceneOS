/* Extra input for the kernel link at its object-count limit. Exercise a
 * callback-only import, a local function and writable data in one file. */
#include <scene/clock.h>

uint64_t sample_base = 23;

static uint64_t sample_now(void) {
    return sample_base;
}

struct sample_entry {
    uint64_t tag;
    uint64_t (*read)(void);
};

const struct sample_entry sample_table[5] = {
    [4] = {42, &sample_now},
    [1] = {17, scene_clock_monotonic_ns},
    [3] = {29, 0}
};
