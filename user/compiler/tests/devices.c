/* Compile the same type definitions with Clang and with SceneOS cc. The
 * two objects exercise AMD64 stack arguments and aggregate returns in both directions. */
#include "ps2_keyboard_protocol.h"
#include "ps2_mouse_protocol.h"

struct two_words {
    uint64_t first, second;
};

struct __attribute__((packed)) odd {
    uint8_t tag;
    uint32_t value;
};

struct large {
    uint64_t first, second, third;
};

_Static_assert(sizeof(struct scene_key_event) == 8, "key result");
_Static_assert(sizeof(struct two_words) == 16, "two register result");
_Static_assert(sizeof(struct odd) == 5, "unaligned result");
_Static_assert(sizeof(struct large) == 24, "hidden pointer result");

typedef struct two_words (*pair_fn)(uint64_t a, uint64_t b);
typedef struct odd (*odd_fn)(uint32_t n);
typedef struct large (*large_fn)(uint64_t a, uint64_t b, uint64_t c);
typedef struct scene_key_event (*key_fn)(struct key_state *state, enum scene_key_code code, bool pressed);

typedef int (*wide_fn)(int, int, int, int, int, int, uint64_t, int, uint8_t, int16_t, int *, uint64_t);
typedef struct large (*six_fn)(int, int, int, int, int, uint64_t);

#ifdef __clang__
#define WIDE host_wide
#define SIX host_six
#define RECORDS host_records
#else
#define WIDE guest_wide
#define SIX guest_six
#define RECORDS guest_records
#endif

struct probe { _Alignas(16) int value; };
struct aligned_pair { _Alignas(16) uint64_t first; uint64_t second; };
typedef struct large (*records_fn)(struct two_words, int, struct probe, struct two_words, int,
                                   struct odd, struct aligned_pair, struct large, int);

/* RDI is the result pointer. The second pair needs two registers with
 * only R9 left, so the pair must spill and the following int gets R9.
 * The five-byte packed argument then leaves a gap before aligned_pair. */
struct large RECORDS(struct two_words a, int b, struct probe c, struct two_words d, int e,
                     struct odd f, struct aligned_pair g, struct large h, int i) {
    volatile uintptr_t address = (uintptr_t)&g;
    if ((address & 15) || a.first != 42 || a.second != UINT64_C(0x100000055) ||
        b != -123 || c.value != 17 || d.first != 19 || d.second != 27 || e != -91 ||
        f.tag != 251 || f.value != 0xabcdef12U || g.first != 61 || g.second != 79 ||
        h.first != 81 || h.second != 82 || h.third != 83 || i != -101)
        return (struct large){0, 0, 0};
    a.first += 1;
    d.second += 2;
    h.third += 3;
    return (struct large){a.first, d.second, h.third};
}

static int check_records(records_fn fn) {
    struct two_words a = {42, UINT64_C(0x100000055)};
    struct two_words d = {19, 27};
    struct large h = {81, 82, 83};
    struct large r = fn(a, -123, (struct probe){17}, d, -91, (struct odd){251, 0xabcdef12U},
                        (struct aligned_pair){61, 79}, h, -101);
    return r.first == 43 && r.second == 29 && r.third == 86 &&
        a.first == 42 && d.second == 27 && h.third == 83;
}

int WIDE(int a, int b, int c, int d, int e, int f, uint64_t g, int h,
         uint8_t i, int16_t j, int *k, uint64_t l) {
    struct probe local;
    volatile uintptr_t address = (uintptr_t)&local;
    return (address & 15) == 0 && a == 1 && b == 2 && c == 3 && d == 4 && e == 5 && f == 6 &&
        g == UINT64_C(0xfedcba9876543210) && h == -8 && i == 250 && j == -300 &&
        *k == 11 && l == UINT64_C(0x10000000c);
}

struct large SIX(int a, int b, int c, int d, int e, uint64_t f) {
    return (struct large){a * 10 + b, c * 100 + d * 10 + e, f};
}

static int check_stack(wide_fn wide, six_fn six) {
    int value = 11;
    if (17 + wide(1, 2, 3, 4, 5, 6, UINT64_C(0xfedcba9876543210), -8, 250, -300,
                  &value, UINT64_C(0x10000000c)) != 18) return 0;
    struct large r = six(1, 2, 3, 4, 5, UINT64_C(0xfedcba9876543210));
    return r.first == 12 && r.second == 345 && r.third == UINT64_C(0xfedcba9876543210);
}

#ifdef __clang__
int host_stack(wide_fn wide, six_fn six, records_fn records) {
    return check_stack(wide, six) && check_records(records);
}

struct two_words host_pair(uint64_t a, uint64_t b) {
    return (struct two_words){a, b};
}

struct odd host_odd(uint32_t n) {
    return (struct odd){19, n};
}

struct large host_large(uint64_t a, uint64_t b, uint64_t c) {
    return (struct large){a, b, c};
}

int host_check(pair_fn pair, odd_fn odd_result, large_fn large_result, key_fn key, struct key_state *state) {
    struct two_words p = pair(42, UINT64_C(0x123456789abcdef0));
    struct odd q = odd_result(0x98765432U);
    struct large r = large_result(71, 82, 93);
    struct scene_key_event e = key(state, SCENE_KEY_CAPS_LOCK, true);
    return p.first == 42 && p.second == UINT64_C(0x123456789abcdef0) &&
        q.tag == 19 && q.value == 0x98765432U && r.first == 71 && r.second == 82 && r.third == 93 &&
        e.code == SCENE_KEY_CAPS_LOCK && e.modifiers == SCENE_KEY_MODIFIER_CAPS_LOCK &&
        e.pressed && !e.repeat;
}
#elif defined(UINT8_MAX)
int host_stack(wide_fn wide, six_fn six, records_fn records);
struct large host_records(struct two_words a, int b, struct probe c, struct two_words d, int e,
                          struct odd f, struct aligned_pair g, struct large h, int i);
int host_wide(int a, int b, int c, int d, int e, int f, uint64_t g, int h,
              uint8_t i, int16_t j, int *k, uint64_t l);
struct large host_six(int a, int b, int c, int d, int e, uint64_t f);
struct two_words host_pair(uint64_t a, uint64_t b);
struct odd host_odd(uint32_t n);
struct large host_large(uint64_t a, uint64_t b, uint64_t c);
int host_check(pair_fn pair, odd_fn odd_result, large_fn large_result, key_fn key, struct key_state *state);

static struct two_words guest_pair(uint64_t a, uint64_t b) {
    return (struct two_words){a, b};
}

static struct odd guest_odd(uint32_t n) {
    return (struct odd){19, n};
}

static struct large guest_large(uint64_t a, uint64_t b, uint64_t c) {
    return (struct large){a, b, c};
}

static int check_results(void) {
    if (!host_stack(guest_wide, guest_six, guest_records) || !check_stack(host_wide, host_six)) return 22;
    if (!check_records(host_records)) return 24;
    int value = 11;
    if (!host_wide(1, 2, 3, 4, 5, 6, UINT64_C(0xfedcba9876543210), -8, 250, -300, &value,
                   host_six(1, 2, 3, 4, 5, UINT64_C(0x10000000c)).third)) return 23;
    struct key_state state;
    for (int i = 0; i < SCENE_KEY_COUNT; ++i) state.down[i] = false;
    state.locks = 0;
    if (!host_check(guest_pair, guest_odd, guest_large, key_transition, &state)) return 1;
    struct scene_key_event repeat = key_transition(&state, SCENE_KEY_CAPS_LOCK, true);
    if (!repeat.repeat || !repeat.pressed || state.locks != LED_CAPS ||
        key_transition(&state, SCENE_KEY_CAPS_LOCK, false).pressed) return 2;
    struct two_words p = host_pair(UINT64_C(0x123456789abcdef0), 98);
    if (p.first != UINT64_C(0x123456789abcdef0) || p.second != 98) return 3;
    struct odd q = host_odd(0xfedcba98U);
    if (q.tag != 19 || q.value != 0xfedcba98U) return 4;
    large_fn indirect = host_large;
    struct large r = indirect(13, 14, 15);
    if (r.first != 13 || r.second != 14 || r.third != 15 || host_large(7, 8, 9).second != 8) return 5;
    pair_fn pair = guest_pair;
    if (pair(19, 23).second != 23) return 21;
    int n = 0;
    int a[] = {n++, n++, n++,};
    if (sizeof(a) != 12 || n != 3 || a[0] || a[1] != 1 || a[2] != 2) return 6;
    return 0;
}

static uint8_t last_led;
static bool send_led(uint8_t byte) {
    last_led = byte;
    return true;
}

static struct scene_ps2_key_decoder keyboard;
static struct scene_ps2_led_state lamps;
static int check_keyboard(void) {
    struct scene_key_event e[2];
    uint8_t pause[] = {0xe1, 0x1d, 0x45, 0xe1, 0x9d, 0xc5};
    for (size_t i = 0; i < sizeof(pause); ++i) {
        if (scene_ps2_decode_key(&keyboard, pause[i], e) != (i == 5 ? 2 : 0)) return 7;
    }
    if (e[0].code != SCENE_KEY_PAUSE || !e[0].pressed || e[1].pressed || e[0].modifiers ||
        e[1].repeat || e[1].code != SCENE_KEY_PAUSE) return 8;
    if (scene_ps2_decode_key(&keyboard, 0xe1, e) || scene_ps2_decode_key(&keyboard, 0x1e, e) != 1 ||
        e[0].code != SCENE_KEY_A || e[0].repeat ||
        !scene_ps2_decode_key(&keyboard, 0x1e, e) || !e[0].repeat ||
        !scene_ps2_decode_key(&keyboard, 0x9e, e) || e[0].pressed) return 9;
    if (scene_ps2_decode_key(&keyboard, 0xe0, e) || !scene_ps2_decode_key(&keyboard, 0x38, e) ||
        e[0].code != SCENE_KEY_RIGHT_ALT || !(e[0].modifiers & SCENE_KEY_MODIFIER_ALTGR)) return 10;
    scene_ps2_led_step(&lamps, 4, 0, send_led);
    if (last_led != 0xed || !scene_ps2_led_reply(&lamps, 0xfe, 1)) return 11;
    scene_ps2_led_step(&lamps, 2, 2, send_led);
    if (!scene_ps2_led_reply(&lamps, 0xfa, 3)) return 12;
    scene_ps2_led_step(&lamps, 2, 4, send_led);
    if (last_led != 4 || !scene_ps2_led_reply(&lamps, 0xfa, 5) || lamps.acknowledged != 4) return 13;
    scene_ps2_led_step(&lamps, 2, 6, send_led);
    scene_ps2_led_step(&lamps, 2, 16, send_led);
    if (lamps.phase != LED_FAILED) return 14;
    return 0;
}

static uint8_t sent[15];
static size_t offset;
static bool command(void *context, uint8_t byte) {
    if (context != sent || offset >= sizeof(sent)) return false;
    sent[offset++] = byte;
    return true;
}

static bool read_id(void *context, uint8_t *out) {
    if (context != sent || (offset != 8 && offset != 15)) return false;
    *out = offset == 8 ? 3 : 4;
    return true;
}

static int check_mouse(void) {
    struct scene_ps2_mouse_transport transport = {command, read_id, sent};
    uint8_t id;
    if (!scene_ps2_mouse_negotiate(&transport, 4, &id) || id != 4 || offset != 15) return 15;
    uint8_t expected[] = {0xf6, 0xf3, 200, 0xf3, 100, 0xf3, 80, 0xf2, 0xf3, 200, 0xf3, 200, 0xf3, 80, 0xf2};
    for (size_t i = 0; i < sizeof(expected); ++i) {
        if (sent[i] != expected[i]) return 16;
    }
    struct scene_ps2_mouse_decoder decoder;
    struct scene_pointer_event event;
    if (!scene_ps2_mouse_decoder_init(&decoder, id)) return 17;
    uint8_t bytes[] = {0, 0x19, 254, 10, 0x1f, 8, 5, 7, 0x7f, 0x48, 1, 2, 3};
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        if (scene_ps2_mouse_decode(&decoder, bytes[i], &event) != (i == 4 || i == 8)) return 18;
        if (i == 4 && (event.delta_x != -2 || event.delta_y != -10 || event.buttons != 9 ||
                       event.changed_buttons != 9 || event.wheel_delta != 1 || event.absolute)) return 19;
    }
    if (event.delta_x != 5 || event.delta_y != -7 || event.horizontal_delta != 1 ||
        event.buttons != 8 || event.changed_buttons != 1 || event.wheel_delta != 0) return 20;
    return 0;
}

int puts(const char *text);

int main(void) {
    int error = check_results();
    if (!error) error = check_keyboard();
    if (!error) error = check_mouse();
    if (error) return error;
    puts("Clang struct arguments and returns, key state, PS/2 keyboard and pointer verified");
    return 0;
}
#elif defined(UINT16_MAX)
_Static_assert(sizeof(uint16_t) == 0, "multiple elif branches selected");
#else
_Static_assert(sizeof(uint8_t) == 0, "missing target macros");
#endif
