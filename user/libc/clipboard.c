#include <clipboard.h>
#include <scene/utf8.h>

static int valid_text(const char *s, uint32_t n) {
    struct scene_utf8_stream stream = {0};
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t out[2];
        const size_t count = scene_utf8_feed(&stream, (uint8_t)s[i], out);
        if (count && (count != 1U || out[0] == SCENE_UTF8_INVALID ||
                out[0] < 32 || (out[0] >= 127 && out[0] < 160))) {
            return 0;
        }
    }
    return !stream.remaining;
}

int transfer_append(struct transfer *t, const struct window_packet *p) {
    if (!p->key || !p->width || p->width > CLIPBOARD_LIMIT || p->x >= p->width ||
        p->y || p->color ||
        p->height != (p->width - p->x > CLIPBOARD_CHUNK ? CLIPBOARD_CHUNK : p->width - p->x) ||
        (p->x && (p->x != t->used || p->key != t->token || p->width != t->total))) {
        t->used = 0;
        return -1;
    }
    t->token = p->key;
    t->total = p->width;
    memcpy(t->text + p->x, p->text, p->height);
    t->used = p->x + p->height;
    if (t->used < t->total) {
        return 0;
    }
    t->used = 0;
    t->text[t->total] = 0;
    return valid_text(t->text, t->total) ? 1 : -1;
}

uint32_t transfer_chunk(struct window_packet *p, const char *text,
        uint32_t total, uint32_t offset) {
    p->x = offset;
    p->width = total;
    p->height = total - offset < CLIPBOARD_CHUNK ? total - offset : CLIPBOARD_CHUNK;
    memcpy(p->text, text + offset, p->height);
    return offset + p->height;
}

static void reply(const struct window_packet *request, const char *text, uint32_t operation,
        uint64_t revision) {
    size_t size = text ? strlen(text) : 0;
    if (size > CLIPBOARD_LIMIT) {
        size = 0;
    }
    uint32_t start = 0;
    do {
        struct window_packet packet = {.operation = operation, .key = request->key,
            .y = (uint32_t)(revision >> 32U), .color = (uint32_t)revision};
        start = transfer_chunk(&packet, size ? text : "", (uint32_t)size, start);
        window_send(&packet);
    } while (start < size);
}

void clipboard_reply(const struct window_packet *request, const char *text) {
    reply(request, text, WINDOW_CLIPBOARD_DATA, 0);
}

void drag_reply(const struct window_packet *request, const char *path, int64_t revision) {
    reply(request, revision < 0 ? 0 : path,
        request->operation == WINDOW_COPY ? WINDOW_FILE_DATA : WINDOW_DRAG_DATA,
        (uint64_t)revision);
}

int drop_receive(struct file_drop *drop, const struct window_packet *p) {
    if (p->operation == WINDOW_DROP) {
        drop->token = p->key;
        drop->x = p->x;
        drop->y = p->y;
        drop->revision = (int64_t)(((uint64_t)p->width << 32U) | p->height);
        drop->path.used = 0;
        return 0;
    }
    int result = -1;
    if (p->operation == WINDOW_DROP_DATA && drop->token && drop->token == p->key &&
        drop->revision >= 0 && p->width < SCENE_PATH_CAP && p->x == drop->path.used) {
        result = transfer_append(&drop->path, p);
        if (result > 0 && drop->path.text[0] != '/') {
            result = -1;
        }
    }
    if (result) {
        drop->token = 0;
    }
    return result;
}
