/* Run with the same TSC object and inline helpers as the native kernel.
 * Exercise CPUID, RDTSC and memory ordering without privileged instructions. */
#include <scene/arch.h>
#include <scene/slab.h>
#include <stddef.h>

#include "clock_math.h"
#include "cpuid.h"
#include "local_timer_math.h"
#include "tsc.h"

#define PLUS_ONE(n) ((n) + 1U)
#define DOUBLE(n) ((n) + (n))
#define ADVANCE(value) PLUS_ONE(DOUBLE(value))
#define SUB(x,y) ((x) - (y))
#define REVERSE(x,y) SUB(y, x)
#define ENDS(a,b,c,d,e,f,g,h,i,j,k,l) SUB(l, a)
_Static_assert(REVERSE(SUB(9, 3), DOUBLE(5)) == 4 &&
    ENDS(1,2,3,4,5,6,7,8,9,10,11,12) == 11 && SUB(45, ',') == 1, "macro argument spans");
#undef REVERSE
#define REVERSE(x) SUB(0, x)
_Static_assert(REVERSE(PLUS_ONE(1)) == -2, "new macro arity");
_Static_assert(ADVANCE(PLUS_ONE(2)) == 7 && PLUS_ONE(PLUS_ONE(3)) == 5, "macro forwarding");
_Static_assert(sizeof(unsigned long long) == 8 && _Alignof(long long int) == 8, "AMD64 integers");
_Static_assert(2ULL * 4294967295U == 8589934590ll && 0xffffffffffffffffLLU == UINT64_MAX &&
    (1ull << 63) > 1LL && 07llu == 7, "64-bit suffixes");
_Static_assert(1U << 5 >= 32 && 5 != 7 && (8 & 3) == 0, "constant precedence");
_Static_assert(sizeof(INT32_MIN) == 4 && sizeof(INT32_MAX) == 4 && INT32_MAX == 2147483647 &&
    INT32_MIN == -2147483647 - 1 && (uint32_t)INT32_MIN == (1U << 31), "signed 32-bit limits");
_Static_assert((int8_t)255 == -1 && (uint8_t)257 == 1 && (int16_t)65535 == -1 &&
    (uint16_t)-1 + 1 == 65536 && (int32_t)UINT32_MAX < 0 && (uint32_t)-1 + 1 == 0,
    "narrowing and promotions");
_Static_assert((_Bool)256 == 1 && !(_Bool)(uint8_t)256 && ~(uint8_t)255 == -256 &&
    (uint64_t)(int8_t)255 == UINT64_MAX && (int64_t)UINT64_MAX == -1 &&
    (uint32_t)(INT32_MIN + 1) == 2147483649U, "nested constant casts");
_Static_assert(UINT8_C(255) == 255 && UINT16_C(0xff00) == 65280 &&
    ~UINT8_C(0) < 0 && ~UINT16_C(1) < 0 && sizeof(UINT16_C(1)) == 4, "promoted small integer macros");
static const uint64_t high_bit = UINT64_C(1) << 63;

enum priority { LOW = 1, NORMAL, HIGH };
static const enum priority minimum[] = { LOW, HIGH, NORMAL, HIGH };

struct flags { uint8_t before; bool ready; uint8_t after; };

struct window { uint64_t base; uint16_t segment; uint8_t first, last; };
struct header { uint32_t count; uint32_t entries[]; };
union packet { struct header head; uint8_t bytes[32]; };
struct tagged {
    uint8_t tag;
    union {
        uint64_t word;
        struct window span;
    };
    uint8_t tail;
};
_Static_assert(sizeof(union packet) == 32 && offsetof(union packet, bytes) == 0 &&
    offsetof(struct tagged, word) == 8 && offsetof(struct tagged, span) == 8 &&
    offsetof(struct tagged, tail) == 24 && sizeof(struct tagged) == 32, "union offsets");

static struct window select_window(int take, struct window *windows, int *calls) {
    return take ? windows[(*calls)++] : (struct window){.segment = 9};
}

static int check_windows(void) {
    union packet packet = {0};
    if (packet.head.count || packet.bytes[31]) return 39;
    packet.head.count = 0x030201;
    if (packet.bytes[0] != 1 || packet.bytes[2] != 3) return 40;
    struct tagged entry = {.tag = 7, .span = {11, 12, 13, 14}, .tail = 15};
    if (entry.word != 11 || entry.span.last != 14 || entry.tail != 15) return 41;
    int calls = 0;
    struct window result = select_window(0, &entry.span, &calls);
    if (calls || result.segment != 9 || result.base || result.first || result.last) return 42;
    result = select_window(1, &entry.span, &calls);
    entry.word = 42;
    if (calls != 1 || result.base != 11 || result.segment != 12 || result.first != 13 ||
            result.last != 14 || entry.tag != 7 || entry.tail != 15) return 43;
    return 0;
}

struct stack_set {
    uint8_t tag;
    _Alignas(16) uint8_t ist[4][32];
    uint8_t tail;
};
_Static_assert(offsetof(struct stack_set, ist) == 16 && offsetof(struct stack_set, tail) == 144 &&
    sizeof(struct stack_set) == 160, "per-CPU stack array layout");
static _Alignas(16) uint8_t stacks[3][32];
static const int matrix[][3] = { [2] = { [1] = 42 }, [0] = { 11, 12, 13 } };

static int check_rows(int rows[][3]);

static int check_rows(int (*rows)[3]) {
    if (sizeof(rows[0]) != 12 || sizeof(*rows) != 12 || &rows[2] - rows != 2 ||
            (uintptr_t)(rows + 1) - (uintptr_t)rows != 12) return 33;
    for (int i = 0; i < 3; ++i, ++rows) {
        for (int j = 0; j < 3; ++j) {
            if ((*rows)[j] != matrix[i][j]) return 34;
        }
    }
    return 0;
}

typedef int32_t (*stereo_pair)[2];
struct buffer { int32_t (*samples)[2]; };
_Static_assert(INT16_MIN == -32768 && INT16_MAX == 32767 &&
    INT16_MAX + 1 == -INT16_MIN && sizeof(INT16_MIN) == 4, "signed sample limits");

static int fill_pairs(int32_t (*pairs)[2]) {
    struct buffer sink = {pairs};
    stereo_pair p = sink.samples;
    if (SUB((++p - pairs), 1) != 0) return 53;
    --p;
    if (sizeof(p) != 8 || sizeof(*p) != 8 || (uintptr_t)(p + 1) - (uintptr_t)p != 8) return 50;
    (*p)[0] = INT16_MAX;
    p[0][1] = INT16_MIN;
    ++p;
    p[0][0] += pairs[0][1];
    p[0][1] += pairs[0][0];
    return p - sink.samples == 1 ? 0 : 51;
}

static int check_stacks(void) {
    int32_t samples[4][2] = {{7, 9}, {0, 0}, {5, -5}, {11, 13}};
    int32_t (*pair)[2] = &samples[1];
    if (fill_pairs(pair) || samples[0][0] != 7 || samples[0][1] != 9 ||
        samples[1][0] != 32767 || samples[1][1] != -32768 ||
        samples[2][0] != -32763 || samples[2][1] != 32762 ||
        samples[3][0] != 11 || samples[3][1] != 13) return 52;
    int local[][3] = { [2] = { [1] = 42 }, [0] = { 11, 12, 13 } };
    int (*inspect)(int [][3]) = check_rows;
    if (sizeof(local) != 36 || sizeof(matrix) != 36 || matrix[1][2] || matrix[2][1] != 42 ||
            local[0][2] != 13 || local[2][0] || local[2][2]) return 35;
    struct stack_set cpus[2] = { [1] = { .tag = 7, .ist = { [3] = { [31] = 19 } }, .tail = 9 } };
    struct stack_set *cpu = cpus + 1;
    if (sizeof(cpu->ist) != 128 || sizeof(cpu->ist[0]) != 32 || ((uintptr_t)stacks & 15) ||
            ((uintptr_t)cpu->ist[3] & 15) || cpu->tag != 7 || cpu->tail != 9 ||
            cpu->ist[3][31] != 19 || cpus[0].ist[3][31]) return 36;
    stacks[2][0] = 71;
    stacks[1][31] = cpu->ist[3][31];
    if (stacks[2][0] != 71 || stacks[1][31] != 19 || stacks[0][31] || stacks[1][0]) return 37;
    return inspect(local);
}

static int check_workers(void) {
    struct flags f = { 0xa5, false, 0x5a };
    uint64_t mask = UINT64_C(1) << 44;
    __atomic_store_n(&f.ready, mask, __ATOMIC_RELEASE);
    if (!__atomic_load_n(&f.ready, __ATOMIC_ACQUIRE) ||
            !__atomic_exchange_n(&f.ready, false, __ATOMIC_ACQ_REL) ||
            __atomic_exchange_n(&f.ready, true, __ATOMIC_RELAXED)) return 25;
    __atomic_store_n(&f.ready, false, __ATOMIC_SEQ_CST);
    __asm__ volatile("sfence" ::: "memory");
    if (f.before != 0xa5 || f.ready || f.after != 0x5a) return 26;

    uint32_t bits = 0;
    uint32_t bit = 1U << 31;
    for (int i = 0; bit; ++i, bit >>= 1U) {
        if (__builtin_clz(bit) != i || __builtin_ctz(bit) != 31 - i ||
                __atomic_fetch_or(&bits, bit, __ATOMIC_ACQ_REL) != ~(bit | (bit - 1U))) return 27;
    }
    if (__atomic_exchange_n(&bits, 0, __ATOMIC_ACQUIRE) != UINT32_MAX ||
            __atomic_fetch_sub(&bits, 1, __ATOMIC_RELEASE) != 0 || bits != UINT32_MAX) return 28;
    if (__atomic_fetch_or(&mask, high_bit, __ATOMIC_SEQ_CST) != UINT64_C(0x100000000000) ||
            __atomic_fetch_sub(&mask, high_bit, __ATOMIC_RELAXED) != (high_bit | UINT64_C(0x100000000000)) ||
            __atomic_exchange_n(&mask, 0, __ATOMIC_RELEASE) != UINT64_C(0x100000000000) || mask) return 29;
    int signed_bits = -7;
    if (__atomic_fetch_or(&signed_bits, 2, __ATOMIC_ACQUIRE) != -7 ||
            __atomic_fetch_sub(&signed_bits, -6, __ATOMIC_RELAXED) != -5 || signed_bits != 1) return 30;

    static const enum priority choices[] = { 1, 3, 2, 3, };
    static const uint64_t table[3] = { 1, UINT64_C(1) << 63 };
    if (sizeof(minimum) != 16 || sizeof(choices) != 16 || ((uintptr_t)choices & 3) ||
            ((uintptr_t)table & 7) || table[1] != high_bit || table[2]) return 31;
    for (int i = 0; i < 4; ++i) {
        if (choices[i] != minimum[i]) return 32;
    }
    return 0;
}

static int check_bits(void) {
    if (high_bit != UINT64_C(0x8000000000000000) || ((uintptr_t)&high_bit & 7)) return 24;
    struct scene_slab_cache cache = SCENE_SLAB_CACHE(struct scene_slab_stats);
    if (cache.size != 16 || cache.alignment != 8 || cache.partial || cache.full) return 19;
    for (int i = 0; i < 64; ++i) {
        unsigned long long word = UINT64_C(1) << i;
        if (__builtin_ctzll(word) != i || __builtin_clzll(word) != 63 - i ||
                __builtin_clzll(word | 1U) != 63 - i) return 20;
    }
    uint32_t ticket = UINT32_MAX;
    if (__atomic_fetch_add(&ticket, 1, __ATOMIC_RELAXED) != UINT32_MAX || ticket != 0) return 21;
    int signed_word = -5;
    if (__atomic_fetch_add(&signed_word, 9, __ATOMIC_RELEASE) != -5 || signed_word != 4) return 22;
    uint64_t wide = UINT64_MAX;
    if (__atomic_fetch_add(&wide, UINT64_C(0x100000001), __ATOMIC_SEQ_CST) != UINT64_MAX ||
            wide != UINT64_C(0x100000000)) return 23;
    return 0;
}

/* Exercise the AP startup publication pattern in user mode too. */
typedef void (*entry_callback)(uint64_t *);

static void enter(uint64_t *value) {
    *value += 3;
}

static int check_callback(void) {
    entry_callback target = 0;
    uint64_t argument = 39;
    if (__atomic_load_n(&target, __ATOMIC_ACQUIRE)) return 64;
    __atomic_store_n(&target, enter, __ATOMIC_RELEASE);
    entry_callback run = __atomic_load_n(&target, __ATOMIC_ACQUIRE);
    if (run != enter) return 65;
    run(&argument);
    __atomic_store_n(&target, 0, __ATOMIC_SEQ_CST);
    if (argument != 42 || __atomic_load_n(&target, __ATOMIC_RELAXED)) return 66;
    return 0;
}

static int check_atomic(void) {
    uint32_t word = 0, expected = 42;
    uint64_t floor = 0, old = 3;
    uint64_t high = UINT64_C(0xf123456789abcdef);
    int weak = 0;
    __atomic_store_n(&word, UINT32_MAX, __ATOMIC_RELEASE);
    if (__atomic_load_n(&word, __ATOMIC_ACQUIRE) != UINT32_MAX) return 1;
    if (__atomic_compare_exchange_n(&word, &expected, 3, weak++,
            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 2;
    if (weak != 1 || expected != UINT32_MAX || word != UINT32_MAX) return 3;
    if (!__atomic_compare_exchange_n(&word, &expected, 3, false,
            __ATOMIC_RELEASE, __ATOMIC_RELAXED) || word != 3 || expected != UINT32_MAX) return 4;
    __atomic_store_n(&word, 0, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&word, __ATOMIC_RELAXED)) return 5;

    __atomic_store_n(&floor, high, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&floor, __ATOMIC_SEQ_CST) != high) return 6;
    if (__atomic_compare_exchange_n(&floor, &old, 2, false,
            __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) || old != high || floor != high) return 7;
    if (scene_clock_publish(&floor, 1) != high || scene_clock_publish(&floor, high + 1) != high + 1 ||
            floor != high + 1) return 8;
    return 0;
}

static int check_queues(void) {
    uint8_t bytes[3] = {17, 0, 29};
    uint8_t old[3] = {47, 2, 59};
    uint16_t words[3] = {0xa13e, 0, 0x417b};
    uint16_t seen[3] = {0xa533, 2, 0xff41};
    int8_t s8 = -123;
    int16_t s16 = -30000;
    struct window slots[4] = {0};
    uint16_t rows[2][2] = {0,};
    int calls = 0;
    struct window first = {0 + ++calls, 3, 4, 5};
    if (slots[0].base || slots[3].last || rows[0][0] || rows[1][1] ||
        calls != 1 || first.base != 1 || first.segment != 3) return 44;

    __atomic_thread_fence(__ATOMIC_RELAXED);
    __atomic_store_n(&bytes[1], 251, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_CONSUME);
    if (__atomic_load_n(&bytes[1], __ATOMIC_ACQUIRE) != 251 ||
        __atomic_fetch_add(&bytes[1], 5, __ATOMIC_RELAXED) != 251 ||
        __atomic_fetch_sub(&bytes[1], 1, __ATOMIC_ACQUIRE) != 0 ||
        __atomic_exchange_n(&bytes[1], 1, __ATOMIC_RELEASE) != 255 ||
        __atomic_fetch_or(&bytes[1], 128, __ATOMIC_ACQ_REL) != 1) return 45;
    if (__atomic_compare_exchange_n(&bytes[1], &old[1], 11, 0, 5, 2) || old[1] != 129 ||
        !__atomic_compare_exchange_n(&bytes[1], &old[1], 11, 0, 5, 2) || old[1] != 129 ||
        bytes[1] != 11 || bytes[0] != 17 || bytes[2] != 29 || old[0] != 47 || old[2] != 59) return 46;

    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    __atomic_store_n(&words[1], 65530, __ATOMIC_SEQ_CST);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    if (__atomic_load_n(&words[1], __ATOMIC_ACQUIRE) != 65530 ||
        __atomic_fetch_add(&words[1], 6, __ATOMIC_RELAXED) != 65530 ||
        __atomic_fetch_sub(&words[1], 1, __ATOMIC_ACQUIRE) != 0 ||
        __atomic_exchange_n(&words[1], 1, __ATOMIC_RELEASE) != 65535 ||
        __atomic_fetch_or(&words[1], 0x8020, __ATOMIC_ACQ_REL) != 1) return 47;
    if (__atomic_compare_exchange_n(&words[1], &seen[1], 71, 0, 5, 2) || seen[1] != 0x8021 ||
        !__atomic_compare_exchange_n(&words[1], &seen[1], 71, 0, 5, 2) || seen[1] != 0x8021 ||
        words[1] != 71 || words[0] != 0xa13e || words[2] != 0x417b ||
        seen[0] != 0xa533 || seen[2] != 0xff41) return 48;
    __atomic_thread_fence(__ATOMIC_ACQ_REL);
    if (__atomic_fetch_or(&s8, 2, 0) != -123 || __atomic_fetch_add(&s8, 3, 0) != -121 ||
        __atomic_exchange_n(&s16, -575, 0) != -30000 || __atomic_fetch_sub(&s16, 25, 0) != -575 ||
        __atomic_load_n(&s8, 0) != -118 || __atomic_load_n(&s16, 0) != -600) return 49;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return 0;
}

static int check_math(void) {
    struct scene_clock_cpu_sync best = {.round_trip_ticks = UINT64_MAX};
    if (!scene_clock_sample(&best, 100, 120, 110) || best.correction_ticks != -15 ||
            scene_clock_sample(&best, 100, 108, 110) || scene_clock_sample(&best, 99, 1, 98)) return 9;
    if (scene_clock_elapsed(10, best.correction_ticks, 1) != 0 ||
            scene_clock_elapsed(UINT64_MAX, 2, 1) != UINT64_MAX - 1 ||
            !scene_clock_sample(&best, 100, 102, 104) || best.correction_ticks != 0) return 10;
    if (scene_clock_to_ns(5, 2) != UINT64_C(2500000000) ||
            scene_clock_to_ns(UINT64_MAX, 1) != UINT64_MAX) return 11;
    struct scene_clock_diagnostics d = {.tsc_reported_hz = 100000000, .tsc_measured_hz = 105000000};
    scene_clock_evaluate_tsc(&d);
    if (d.tsc_check != SCENE_CLOCK_TSC_MATCH || d.tsc_deviation_ppm != 50000) return 12;
    ++d.tsc_measured_hz;
    scene_clock_evaluate_tsc(&d);
    if (d.tsc_check != SCENE_CLOCK_TSC_MISMATCH || d.tsc_deviation_ppm != 50000) return 13;

    uint64_t hz = 0;
    uint32_t count = 0;
    if (!scene_local_timer_measure_frequency(110, 10, 2, 1000000, &hz) || hz != 50000000 ||
            scene_local_timer_measure_frequency(110, 10, 2, UINT64_MAX, &hz)) return 14;
    if (!scene_local_timer_one_shot_count(hz, 21, &count) || count != 2 ||
            scene_local_timer_one_shot_count(hz, UINT64_MAX, &count) ||
            !scene_local_timer_periodic_count(105, 10, &count) || count != 11) return 15;
    return 0;
}

static int check_hardware(void) {
    const uint64_t before = scene_arch_timestamp_counter();
    struct cpuid_result cpu = read_cpuid(0);
    if (!before || !cpu.eax || !cpu.ebx || !cpu.ecx || !cpu.edx ||
            scene_arch_timestamp_counter() <= before) return 16;
    struct cpuid_result features = read_cpuid(1);
    uint32_t words[2] = {1, 99};
    uint32_t b, c, d;
    int calls = 0;
    __asm__ volatile("cpuid" : "+a"(words[calls++]), "=b"(b), "=c"(c), "=d"(d));
    if (calls != 1 || words[1] != 99 || words[0] != features.eax || b != features.ebx ||
            c != features.ecx || d != features.edx) return 38;
    uint64_t hz = 0;
    if (cpu.eax >= 0x15U) {
        struct cpuid_result leaf = read_cpuid(0x15U);
        hz = scene_x86_tsc_frequency_from_cpuid(cpu.eax, leaf.eax, leaf.ebx, leaf.ecx);
    }
    if (scene_arch_timestamp_counter_frequency_hz() != hz ||
            scene_x86_tsc_frequency_from_cpuid(0x15, 2, 500, 24000000) != UINT64_C(6000000000) ||
            scene_x86_tsc_frequency_from_cpuid(0x15, 0, 500, 24000000)) return 17;
    return 0;
}

#define JOINED(x,y) ((x) + \
    (y))
#define CAPTION "Sc" /* adjacent */ "ene" \
    "OS"
enum { TITLE_SIZE = 15 };
struct caption {
    uint8_t marker;
    char name[8];
    uint8_t end;
};
static const char prefix[] = "a";
static _Alignas(16) const char caption[] = CAPTION;
static const struct caption fixed = {0x5a, "A\0" "BC", 0xa5};
static char writable[5] = "x" "y";
static const char lines[][4] = {"a" "b", "123"};

static int check_strings(void) {
    char partial[] = "a\0" "b";
    char exact[3] = "a" "b";
    uint8_t bytes[6] = "xy";
    struct caption item = {.marker = 7, .name = CAPTION, .end = 9};
    enum { TITLE_SIZE = sizeof(item.name), LAST = TITLE_SIZE - 1, MORE };
    _Static_assert(TITLE_SIZE == JOINED(3, 5) && MORE == 8, "local " "constant");
    _Static_assert(sizeof("a" "b") == 3 && sizeof(caption) == 8, "adjacent length");
    if (sizeof(partial) != 4 || partial[1] || partial[2] != 'b' || partial[3] ||
            sizeof(exact) != 3 || exact[1] != 'b' || exact[2] || bytes[1] != 'y' || bytes[5]) return 54;
    if (prefix[1] || ((uintptr_t)caption & 15U) || fixed.marker != 0x5a || fixed.end != 0xa5 ||
            fixed.name[1] || fixed.name[2] != 'B' || fixed.name[7] ||
            writable[1] != 'y' || writable[4] || lines[0][3] || lines[1][2] != '3' || lines[1][3]) return 55;
    writable[4] = 9;
    if (item.name[LAST]) return 59;
    if (writable[4] != 9 || item.marker != 7 || item.end != 9 ||
            caption[6] != 'S' || caption[LAST]) return 56;
    for (unsigned i = 0; i < TITLE_SIZE; ++i) if (item.name[i] != caption[i]) return 57;
    {
        enum { LAST = 3, LIMIT = LAST + 1 };
        int a[LIMIT] = {[LAST] = 42};
        _Static_assert(sizeof(a) == 16, "inner size");
        if (a[3] != 42) return 58;
    }
    return LAST == 7 ? 0 : 59;
}

_Static_assert(TITLE_SIZE == 15, "outer scope");

/* Each exit shares one cleanup path. A label and a variable may have
 * the same spelling, and the label is private to this function. */
static int check_labels(int stop) {
    int done = 0;
    int n = 0;
retry:
    for (int i = 0; i < 4; ++i) {
        ++n;
        if (n == stop) goto done;
        done += n;
        if (n == 3) goto retry;
    }
    goto finish;
done /* cleanup */ :
    done += 10;
finish:
    return done;
}

/* This record is larger than a function frame. */
struct persistent_state { uint64_t values[4097]; };

static int persistent(int round) {
    static struct persistent_state state;
    static int values[2][3] = {{1}, {2, 3}};
    static const unsigned bias = 3;
    if (((uintptr_t)&state & 7) || state.values[4096] != (uint64_t)round ||
        values[0][0] != round + 1 || values[1][1] != (int)bias || values[1][2]) return 0;
    ++state.values[4096];
    ++values[0][0];
    return 1;
}

int puts(const char *text);

int main(void) {
    static const int limits[] = {(int8_t)255, (uint16_t)-1, (int32_t)(1U << 31), (_Bool)256};
    if (limits[0] != -1 || limits[1] != 65535 || limits[2] != INT32_MIN || limits[3] != 1) return 64;
    static const char literal[] = "ab\b", padded[6] = "ab", exact[3] = "xy";
    if (sizeof(literal) != 4 || literal[2] != 8 || literal[3] ||
            padded[5] || sizeof(exact) != 3 || exact[1] != 'y') return 18;
    static const uint8_t zero[512];
    static const uint64_t empty[3][5];
    for (unsigned i = 0; i < sizeof(zero); ++i) if (zero[i]) return 60;
    if (empty[0][0] || empty[2][4] || ((uintptr_t)empty & 7)) return 61;
    if (check_labels(2) != 11 || check_labels(6) != 25 || check_labels(0) != 28) return 62;
    if (!persistent(0) || !persistent(1)) return 63;
    int error = check_strings();
    if (!error) error = check_callback();
    if (!error) error = check_atomic();
    if (!error) error = check_bits();
    if (!error) error = check_workers();
    if (!error) error = check_stacks();
    if (!error) error = check_windows();
    if (!error) error = check_queues();
    if (!error) error = check_math();
    if (!error) error = check_hardware();
    if (error) return error;
    puts("CPUID, TSC, stack rows, clock arithmetic, bit scans and 8/16/32/64-bit atomics verified");
    return 0;
}
