/* Extra input for the kernel link at its object-count limit. Exercise a
 * callback-only import and both read-only and writable relocations. */
#include <scene/clock.h>

uint64_t sample_base = 23;
/* Interleaved names must coalesce without disturbing the relocation
 * indices or sharing the padding of an ordinary writable object. */
__attribute__((section(".data.sample"), used))
static uint8_t sample_head = 11;

__attribute__((used, section(".data.other")))
static char sample_tag[4] = "cc";

__attribute__((section(".data.sample")))
static uint64_t sample_tail[2] = {37, 41};

static uint64_t sample_spare;
uint64_t *sample_refs[4] = {
    [3] = &sample_base,
    [1] = &sample_spare,
    [0] = 0
};

static uint64_t sample_now(void) {
    return sample_base + sample_head + sample_tail[1] + (uint64_t)sample_tag[0];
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
