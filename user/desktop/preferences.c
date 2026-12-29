#include "windows.h"
#include <preferences.h>
#include <pinyin.h>

#define CONFIG "/data/SCENE.CFG"
#define STAGING "/data/SCENE.TMP"

struct record {
    char magic[8];
    struct preferences values;
    uint32_t checksum;
};

_Static_assert(sizeof(struct record) == 32U, "Settings disk layout changed");

struct preferences settings = DEFAULT_PREFERENCES;
static struct record saved;
static uint32_t version = 1;
static int exists;
static int verified;

static int valid(const struct preferences *p) {
    return p->theme <= 1 && (p->scale == 100 || p->scale == 125 || p->scale == 150) &&
        p->layout >= SCENE_KEYBOARD_LAYOUT_US && p->layout <= SCENE_KEYBOARD_LAYOUT_AR &&
        p->pinyin <= 1 && (p->speed == 50 || p->speed == 100 || p->speed == 150);
}

static struct record encode(struct preferences p) {
    struct record r = {.values = p};
    memcpy(r.magic, "SCENEUI1", sizeof(r.magic));
    const uint8_t *bytes = (const uint8_t *)&r;
    uint32_t sum = 2166136261U;
    for (size_t i = 0; i < offsetof(struct record, checksum); ++i) {
        sum = (sum ^ bytes[i]) * 16777619U;
    }
    r.checksum = sum;
    return r;
}

static int decode(const struct record *r) {
    const struct record expected = encode(r->values);
    return valid(&r->values) && !memcmp(r, &expected, sizeof(expected));
}

static int load(struct record *r, int64_t revision) {
    const int fd = fs_guarded(revision, SCENE_SYS_OPEN, CONFIG, SCENE_O_STABLE);
    if (fd < 0) {
        return fd;
    }
    char extra;
    const int ok = read(fd, r, sizeof(*r)) == sizeof(*r) && read(fd, &extra, 1) == 0;
    if (close(fd)) {
        return -SCENE_EIO;
    }
    return ok && decode(r) ? 0 : -SCENE_EINVAL;
}

static int store(void) {
    verified = 0;
    const int64_t revision = fs_revision();
    if (revision < 0) {
        return SCENE_EIO;
    }
    struct record old;
    const int result = load(&old, revision);
    if (result != 0 && result != -SCENE_ENOENT) {
        return result == -SCENE_EINVAL ? SCENE_EEXIST : -result;
    }
    if (exists != (result == 0) || (exists && memcmp(&old, &saved, sizeof(old)))) {
        return SCENE_EAGAIN;
    }
    const struct record next = encode(settings);
    if (exists && !memcmp(&next, &saved, sizeof(next))) {
        verified = 1;
        return 0;
    }
    /* A first save uses no-replace publication. An update is one fixed
     * size WRITE under the FAT journal and never truncates the old file. */
    const int fd = fs_guarded(revision, SCENE_SYS_OPEN, exists ? CONFIG : STAGING,
        SCENE_O_TRACK_REVISION | (exists ? SCENE_O_RDWR :
        SCENE_O_CREAT | SCENE_O_WRONLY | SCENE_O_EXCL | SCENE_O_PRIVATE));
    if (fd < 0) {
        return -fd;
    }
    const int64_t n = write(fd, &next, sizeof(next));
    int error = n == sizeof(next) ? 0 : n < 0 ? (int)-n : SCENE_EIO;
    if (exists) {
        if (close(fd) && !error) {
            error = SCENE_EIO;
        }
    } else {
        if (!error) {
            error = -publish(fd, CONFIG);
        }
        if (error && publish(fd, 0)) {
            (void)close(fd);
        }
    }
    if (!error) {
        saved = next;
        exists = 1;
        verified = 1;
    }
    return error;
}

static void advance(void) {
    if (!++version) {
        ++version;
    }
}

void preferences_input(void) {
    settings.layout = composition.layout;
    settings.pinyin = ime.enabled;
    advance();
}

static int apply(struct preferences p) {
    if (!valid(&p)) {
        return SCENE_EINVAL;
    }
    const int error = output_change(p.scale, p.theme);
    if (error) {
        return error;
    }
    cancel_composition();
    composition.layout = (enum scene_keyboard_layout)p.layout;
    ime.enabled = p.pinyin != 0;
    settings = p;
    advance();
    redraw = 1;
    return 0;
}

void preferences_init(void) {
    const int64_t revision = fs_revision();
    const int error = revision >= 0 ? load(&saved, revision) : -SCENE_EIO;
    if (!error) {
        exists = 1;
        verified = 1;
        struct preferences p = saved.values;
        if (!output_fits(p.scale)) {
            p.scale = 100;
        }
        if (!apply(p)) {
            puts("Desktop loaded preferences");
            return;
        }
    }
    if (error != -SCENE_ENOENT) {
        puts("Desktop using default preferences");
    }
}

static uint32_t request(int id, const struct window_packet *p) {
    const struct window *w = windows + id;
    if (w->app != APP_SETTINGS || !w->ready || w->closing || w->overflow ||
        w->minimized || focus != id) {
        return SCENE_EACCES;
    }
    if (p->operation == WINDOW_SETTINGS_GET) {
        return 0;
    }
    if ((p->operation != WINDOW_SETTINGS_SET && p->operation != WINDOW_SETTINGS_SAVE) ||
        p->y || p->color || p->width || p->height || p->key) {
        return SCENE_EINVAL;
    }
    if (p->x != version) {
        return SCENE_EAGAIN;
    }
    struct preferences proposal;
    memcpy(&proposal, p->text, sizeof(proposal));
    const int error = apply(proposal);
    return (uint32_t)(error || p->operation != WINDOW_SETTINGS_SAVE ? error : store());
}

void preferences_request(int id, const struct window_packet *p) {
    struct window *w = windows + id;
    if (w->app == APP_SETTINGS) {
        w->settings_status = request(id, p);
        w->settings_version = 0;
    }
}

void preferences_sync(int id) {
    struct window *w = windows + id;
    if (w->settings_version == version || w->count >= EVENT_LIMIT) {
        return;
    }
    struct window_packet *p = enqueue(id, WINDOW_SETTINGS_STATE, w->settings_status, 0, 0);
    if (p) {
        memcpy(p->text, &settings, sizeof(settings));
        p->x = version;
        p->width = output_fits(150) ? 150U : output_fits(125) ? 125U : 100U;
        p->color = verified && !memcmp(&saved.values, &settings, sizeof(settings));
        w->settings_version = version;
        w->settings_status = 0;
    }
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
int preferences_test(void) {
    const struct preferences p = DEFAULT_PREFERENCES;
    const struct record original = encode(p);
    struct preferences arabic = p;
    arabic.layout = SCENE_KEYBOARD_LAYOUT_AR;
    const struct record ar_record = encode(arabic);
    if (!decode(&ar_record) || ar_record.values.layout != SCENE_KEYBOARD_LAYOUT_AR) {
        return 0;
    }
    if (!decode(&original)) {
        return 0;
    }
    for (size_t i = 0; i < sizeof(original); ++i) {
        struct record damaged = original;
        ((uint8_t *)&damaged)[i] ^= 1U;
        if (decode(&damaged)) {
            return 0;
        }
    }
    struct window_packet packet = {.operation = WINDOW_SETTINGS_SET, .x = version};
    windows[0] = (struct window){.pid = 4, .ready = 1, .open = 1};
    focus = 0;
    memcpy(packet.text, &p, sizeof(p));
    if (request(0, &packet) != SCENE_EACCES) {
        return 0;
    }
    windows[0].app = APP_SETTINGS;
    ++packet.x;
    if (request(0, &packet) != SCENE_EAGAIN) {
        return 0;
    }
    --packet.x;
    focus = 1;
    if (request(0, &packet) != SCENE_EACCES) {
        return 0;
    }
    focus = 0;
    for (size_t i = 0; i < sizeof(p); i += 4U) {
        memcpy(packet.text, &p, sizeof(p));
        memset(packet.text + i, 255, 4);
        if (request(0, &packet) != SCENE_EINVAL || version != 1) {
            return 0;
        }
    }
    windows[0] = (struct window){0};
    focus = -1;
    return 1;
}
#endif
