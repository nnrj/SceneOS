#include <scene.h>
#include <scene.h>
#include <errno.h>
#include <stdbool.h>
#include <stdbool.h>
#include <stdint.h>
#ifndef SCENE_SYS_ABI
bad header
#else
#define BOTH 33
#define MIX (BOTH + 9)
#endif
#if !defined BOTH
bad conditional
#endif
#if defined(BOTH)
static _Thread_local int scratch[2];
#endif

static bool initial_flag = 1;
static uint16_t initial_mode = 0777U;
static uint64_t initial_address = UINT64_C(0xfedcba9876543210);
static const uint64_t tls_address = (UINT64_C(1) << 47) - (16U + 3U) * 4096U;
static const uint32_t wrapped = (0xffffffffU + 3U) * 21U;
_Static_assert(sizeof("invisible") == 10 && (UINT64_C(1) << 63) > 0xffffffffU, "wide constants");
_Static_assert(-7 / 3 == -2 && -7 % 3 == -1 && -1 < 2L && -1U > 2, "signed arithmetic");
_Static_assert(~UINT64_C(0) + 1U == 0 && (0x80000000U >> 31) == 1, "unsigned arithmetic");

struct record {
    char c;
    uint16_t n;
    uint64_t values[2];
    struct scene_event event;
};
_Static_assert(sizeof(struct record) == 56, "host and guest layout");
_Static_assert(sizeof(bool) == 1, "one byte boolean");
enum item { FIRST = 2, NEXT, COUNT = FIRST + NEXT, };
enum flags { LOW = 1U << 1, HIGH = 1U << 4, PAIR = HIGH | LOW };
struct __attribute__((packed)) packed_outer {
    uint8_t prefix;
    struct record nested;
    uint32_t suffix;
};
_Static_assert(sizeof(struct packed_outer) == 61, "packed nested record");
_Static_assert(offsetof(struct packed_outer, nested.values) == 9 &&
    offsetof(struct packed_outer, suffix) == 57, "packed member offsets");

static _Alignas(16) uint8_t zero_area[17];
_Alignas(16) static uint8_t state[] = { [6] = 31, 17, [2] = 9, 4 };
_Alignas(16) static const uint8_t defaults[512] = {
    [24] = 0x80, 0x1f, [0] = 0x7f, 3
};
static int check_alignment(void) {
    static const uint8_t little[] = { [4] = 6, [0] = 42 };
    int calls = 0;
    int local[] = { [FIRST + 2] = ++calls, [1] = 2, 7 };
    uint8_t pad[offsetof(struct packed_outer, nested.values)];
    if (((uintptr_t)defaults & 15) || ((uintptr_t)zero_area & 15) ||
            ((uintptr_t)state & 15) || sizeof(pad) != 9) return 16;
    if (sizeof(state) != 8 || state[0] || state[2] != 9 || state[3] != 4 ||
            state[4] || state[6] != 31 || state[7] != 17 || zero_area[16]) return 17;
    if (sizeof(local) != 20 || calls != 1 || local[0] || local[1] != 2 ||
            local[2] != 7 || local[3] || local[4] != 1 || sizeof(little) != 5 ||
            little[0] != 42 || little[1] || little[4] != 6) return 18;
    for (size_t i = 0; i < sizeof(defaults); ++i) {
        int expected = i == 0 ? 0x7f : i == 1 ? 3 : i == 24 ? 0x80 : i == 25 ? 0x1f : 0;
        if (defaults[i] != expected) return 19;
    }
    return 0;
}

struct bounds { uint64_t first, end; };
struct table {
    _Alignas(16) uint32_t count;
    struct bounds items[3];
};
static struct table ranges = {2, {{0, 1U << 8}, {.end = UINT64_C(1) << 41, .first = 512}}};
static const struct packed_outer packed[2] = {
    {.prefix = 7, .nested.values = {11, 33}, .suffix = 0xabc},
};

bool truth(bool value) {
    return value;
}

int shadow(int FIRST) {
    return FIRST + NEXT;
}

long combine(int a, int b, long c, long d, long e, long f) {
    return a + 2*b + 3*c + 4*d + 5*e + 6*f;
}

/* Distinct declarations of the same name retain separate storage across
 * calls. Changing the initialized row must also survive a recursive call. */
static int saved(int level) {
    static struct record state;
    static int rows[][2] = {{7, 10}, {1}};
    static char text[] = "ok";
    static const int initial = 7;
    if (level == 0) {
        if (state.n || rows[0][0] != initial || text[0] != 'o' || text[2]) return 0;
        state.n = 2;
        rows[0][0] = 9;
        text[0] = 'n';
        return saved(1);
    }
    {
        static int state = 3;
        if (++state != 3 + level) return 0;
    }
    return state.n++ == 1 + level && rows[0][0]++ == 8 + level &&
        rows[1][1] == 0 && text[0] == 'n' && sizeof(rows) == 16;
}

int main(void) {
    if (!saved(0) || !saved(2)) return 19;
    int error = check_alignment();
    if (error) return error;
    if (((uintptr_t)&ranges & 15) || ranges.count != 2 || ranges.items[0].end != 256 ||
        ranges.items[1].first != 512 || ranges.items[1].end != UINT64_C(0x20000000000) ||
        ranges.items[2].first || ranges.items[2].end || packed[0].prefix != 7 ||
        packed[0].nested.values[1] != 33 || packed[0].suffix != 0xabc || packed[1].prefix) return 14;
    ranges.items[2] = ranges.items[1];
    if (ranges.items[2].first != 512) return 15;
    if (tls_address != UINT64_C(0x7ffffffed000) || ((uintptr_t)&tls_address & 7) || wrapped != 42)
        return 13;
    if (!initial_flag || initial_mode != 511 ||
            initial_address != UINT64_C(0xfedcba9876543210)) return 11;
    initial_flag = false;
    initial_mode &= 0111U;
    ++initial_address;
    if (initial_flag || initial_mode != 73 ||
            initial_address != UINT64_C(0xfedcba9876543211)) return 12;
    struct packed_outer obj;
    obj.nested.values[1] = UINT64_C(0x8000000000000001);
    if (PAIR != 18 || (uint8_t *)&obj.suffix - (uint8_t *)&obj != offsetof(struct packed_outer, suffix) ||
        (uint8_t *)&obj.nested.values[1] - (uint8_t *)&obj != 17 ||
        obj.nested.values[1] != UINT64_C(0x8000000000000001)) return 10;
    if (UINT64_C(0xffffffffffffffff) != 18446744073709551615U ||
        UINT64_MAX + 1 || (UINT64_C(0x8000000000000000) >> 63) != 1 ||
        sizeof(UINT32_C(0x10ffff)) != 4 || sizeof(UINT64_C(1)) != 8 ||
        UINT32_C( 4294967295 ) + 1 || 0xffffffffffffffff != 0xffffffffffffffffLU) return 9;
    enum item values_by_id[COUNT];
    volatile bool flag = (uint64_t)UINT32_MAX + 1;
    values_by_id[FIRST] = NEXT;
    if (flag != true || truth(256) != 1 || truth(0) != false ||
        shadow(7) != 10 || sizeof(values_by_id) != 20 || values_by_id[2] != 3 ||
        UINT64_MAX != UINTPTR_MAX || UINT32_MAX != 4294967295U) return 8;
    if (scratch[0] || scratch[1] || errno) return 5;
    scratch[1] = 31;
    if (open("/missing", 0) != -SCENE_ENOENT || errno != SCENE_ENOENT ||
        scratch[1] != 31 || scratch[0] || &scratch[0] == &errno) return 6;
    puts("Local-exec TLS and dynamic errno verified");
    struct record data[2];
    struct record *p = &data[1];
    struct scene_abi_info info;
    if (scene_abi_query(&info) != 32 || info.machine != 62 || info.page_size != 4096 ||
        !(info.calls[0] & ((uint64_t)1 << SCENE_SYS_ABI))) return 1;
    p->event.horizontal = -2;
    p->values[1] = (uint64_t)-1;
    p->n = 65535;
    if (p->n++ != 65535 || p->n || data[1].event.key != 0xfffffffe ||
        p->values[1] / 3 != 6148914691236517205 || p->values[1] % 7 != 1 ||
        (p->values[1] >> 63) != 1 || sizeof(data) != 112) return 2;
    int values[2 * (3 + 1) - 1] = {1, combine(1, 2, 3, 4, 5, 6), -3,};
    unsigned i = 0;
    if (sizeof(values) != 28 || values[1] != 91 || values[2] != -3 || values[6] != 0 ||
        sizeof(data[i++].values) != 16 || sizeof(*p) != sizeof(data[0]) || i != 0 ||
        sizeof("hi") != 3 || sizeof(puts("never")) != 4 ||
        p - data != 1 || data - p != -1 || &values[5] - values != 5) return 4;
    unsigned sum = 0;
    do {
        if (++i == 2) continue;
        sum += i;
    } while (i < 5);
    if (sum != 13 || 1 + combine(1, 2, 3, 4, 5, 6) != 92 || MIX != 42) return 3;
    unsigned hi = 0x80000000U;
    long negative = -64;
    i = 0;
    values[i++] <<= 2 + 1;
    if (i != 1 || values[0] != 8 || (hi >>= 31) != 1 || hi != 1 ||
        (negative >>= 3) != -8 || (p->values[1] >>= 60) != 15 ||
        (p->values[1] <<= 36) != 1030792151040) return 7;
    return puts("Guest header guards, unsigned math and nested ABI layout verified");
}
