#ifndef SCENE_CLIPBOARD_H
#define SCENE_CLIPBOARD_H

#include <window.h>

#define CLIPBOARD_LIMIT 4095U
#define CLIPBOARD_CHUNK ((uint32_t)sizeof(((struct window_packet *)0)->text))

struct transfer {
    char text[CLIPBOARD_LIMIT + 1U];
    uint32_t token, total, used;
};

/* A nonzero token describes one ordered transaction. Only a successful
 * final record exposes the text. 0 = pending, 1 = complete, -1 = invalid. */
int transfer_append(struct transfer *t, const struct window_packet *p);
uint32_t transfer_chunk(struct window_packet *p, const char *text,
    uint32_t total, uint32_t offset);
void clipboard_reply(const struct window_packet *request, const char *text);
void drag_reply(const struct window_packet *request, const char *path, int64_t revision);

struct file_drop {
    struct transfer path;
    int64_t revision;
    uint32_t x, y, token;
};

int drop_receive(struct file_drop *drop, const struct window_packet *p);

#endif
