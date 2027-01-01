#include "windows.h"
#include <clipboard.h>
#include <scene/keys.h>

/* Only a shortcut or a desktop menu can start a transaction or choose its target.
 * Never retain a window slot across dispatches, as it can be recycled. */
static struct transfer clip;
static int optional;
static uint32_t serial;
static uint64_t source, waiting, deadline;
static int available;
static int file;
static uint64_t revision;
static const char *hint;
static uint64_t expires;

static void notify(const char *text) {
    hint = text;
    expires = now_ns() + UINT64_C(1200000000);
    redraw = 1;
}

int clipboard_has_path(void) {
    return available && file && !source;
}

const char *clipboard_hint(void) {
    return hint;
}

static void paste(int id) {
    const int packets = (int)((clip.total + CLIPBOARD_CHUNK - 1U) / CLIPBOARD_CHUNK);
    if (!available) {
        notify("Empty");
        return;
    }
    if (file && windows[id].paste_file) {
        send_drop(id, &clip, revision, UINT32_MAX, UINT32_MAX);
        return;
    }
    if (windows[id].count + packets > EVENT_LIMIT) {
        window_input_lost(id);
        return;
    }
    uint32_t offset = 0;
    while (offset < clip.total) {
        struct window_packet *p = enqueue(id, WINDOW_PASTE, clip.token, 0, 0);
        if (!p) {
            return;
        }
        offset = transfer_chunk(p, clip.text, clip.total, offset);
    }
}

static void finish(int success) {
    optional = 0;
    available = success;
    source = 0;
    if (!success) {
        clip = (struct transfer){0};
        file = 0;
        revision = 0;
    }
    notify(success ? "Copied" : "No copy");
    if (waiting && focus >= 0 && windows[focus].pid == waiting) {
        if (success) {
            paste(focus);
        } else {
            window_input_lost(focus);
        }
    }
    waiting = 0;
}

void clipboard_receive(uint64_t sender, const struct window_packet *p) {
    if (!source || sender != source || p->key != serial) {
        return;
    }
    if (now_ns() >= deadline || p->x != clip.used) {
        finish(0);
        return;
    }
    /* Plain Ctrl+C can clear a terminal input or a filename edit instead of
     * copying. Only this request may leave the previous clipboard intact. */
    if (p->operation == WINDOW_COPY_SKIP && optional && !clip.used) {
        source = 0;
        optional = 0;
        if (waiting && focus >= 0 && windows[focus].pid == waiting) {
            paste(focus);
        }
        waiting = 0;
        return;
    }
    if (p->operation == WINDOW_COPY_SKIP) {
        finish(0);
        return;
    }
    if (optional) {
        available = 0;
        clip = (struct transfer){0};
        optional = 0;
    }
    const int is_file = p->operation == WINDOW_FILE_DATA;
    const uint64_t version = ((uint64_t)p->y << 32U) | p->color;
    const int id = window_from_pid(sender);
    if ((is_file && (id < 0 || !windows[id].drag_source || version > INT64_MAX ||
            p->width >= SCENE_PATH_CAP)) || (!is_file && version) ||
            (p->x && (file != is_file || version != revision))) {
        finish(0);
        return;
    }
    file = is_file;
    revision = version;
    struct window_packet data = *p;
    data.y = data.color = 0;
    const int result = transfer_append(&clip, &data);
    if (result) {
        finish(result > 0 && (!file || clip.text[0] == '/'));
    }
}

int clipboard_waiting(void) {
    return waiting != 0 || (optional && source != 0);
}

void clipboard_service(void) {
    if (!source && !hint) {
        return;
    }
    const uint64_t now = now_ns();
    if (hint && now >= expires) {
        hint = 0;
        redraw = 1;
    }
    if (source && (now >= deadline || window_from_pid(source) < 0)) {
        finish(0);
    }
}

int clipboard_key(uint32_t code, uint32_t modifiers, int repeat) {
    const int ctrl = (modifiers & SCENE_KEY_MODIFIER_CONTROL) != 0;
    const int shift = (modifiers & SCENE_KEY_MODIFIER_SHIFT) != 0;
    if (modifiers & (SCENE_KEY_MODIFIER_ALT | SCENE_KEY_MODIFIER_ALTGR)) {
        return 0;
    }
    const struct window *w = &windows[focus];
    const int conditional = ctrl && !shift && code == SCENE_KEY_C &&
        (w->selectable || (w->item_view && w->paste_file));
    const int copy = conditional || (ctrl && (code == SCENE_KEY_INSERT ||
        (code == SCENE_KEY_C && (shift || !w->accepts_text))));
    const int insert = (ctrl && code == SCENE_KEY_V) ||
        (!ctrl && shift && code == SCENE_KEY_INSERT);
    const int clear = ctrl && shift && code == SCENE_KEY_DELETE;
    if (!clear && (!w->clipboard || (!insert && !copy))) {
        return 0;
    }
    if (repeat) {
        return 1;
    }
    cancel_composition();
    if (clear || copy) {
        /* Keep a completed value until the client decides whether this
         * Ctrl+C is a copy. Never expose an earlier partial transaction. */
        if (!conditional || source) {
            clip = (struct transfer){0};
            file = 0;
            revision = 0;
            available = 0;
        }
        optional = conditional;
        source = 0;
        if (clear) {
            notify("Cleared");
        } else {
            if (!++serial) {
                ++serial;
            }
            if (enqueue(focus, WINDOW_COPY, serial, conditional, 0)) {
                deadline = now_ns() + UINT64_C(2000000000);
                source = w->pid;
            }
        }
    } else if (source) {
        /* Keep later input (including Enter) behind this paste. IPC,
         * painting and process exit continue while the source replies. */
        waiting = w->pid;
    } else {
        paste(focus);
    }
    return 1;
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
static void copy_key(void) {
    clipboard_key(SCENE_KEY_C, SCENE_KEY_MODIFIER_CONTROL, 0);
}

int clipboard_test(void) {
    struct window *a = windows;
    struct window *b = windows + 1;
    *a = (struct window){.pid = 9, .ready = 1, .open = 1, .clipboard = 1};
    *b = (struct window){.pid = 10, .ready = 1, .open = 1, .clipboard = 1, .head = QUEUE - 1};
    focus = 0;
    copy_key();
    struct window_packet p = {.operation = WINDOW_CLIPBOARD_DATA, .key = serial};
    static char text[CLIPBOARD_LIMIT + 1U];
    memset(text, 'a', CLIPBOARD_LIMIT);
    memcpy(text + CLIPBOARD_CHUNK - 1U, "\xe4\xbd\xa0", 3);
    uint32_t offset = transfer_chunk(&p, text, CLIPBOARD_LIMIT, 0);
    clipboard_receive(b->pid, &p);
    ++p.key;
    clipboard_receive(a->pid, &p);
    if (clip.used || !source || a->count != 1 || a->events[0].key != serial) {
        return 0;
    }
    --p.key;
    clipboard_receive(a->pid, &p);
    focus = 1;
    clipboard_key(SCENE_KEY_V, SCENE_KEY_MODIFIER_CONTROL, 0);
    if (b->count || !waiting || clip.used != offset) {
        return 0;
    }
    while (offset < CLIPBOARD_LIMIT) {
        offset = transfer_chunk(&p, text, CLIPBOARD_LIMIT, offset);
        clipboard_receive(a->pid, &p);
    }
    if (waiting || !available || source || !b->count) {
        return 0;
    }
    static struct transfer receiver;
    for (int i = 0; i < b->count; ++i) {
        const struct window_packet *packet = &b->events[(b->head + i) % QUEUE];
        if (packet->operation != WINDOW_PASTE ||
            transfer_append(&receiver, packet) != (i + 1 == b->count)) {
            return 0;
        }
    }
    clipboard_receive(a->pid, &p);
    if (!available || strcmp(receiver.text, text)) {
        return 0;
    }
    const int before = b->count;
    paste(1);
    if (b->count != before + 1 || !b->overflow ||
        b->events[(b->head + before) % QUEUE].operation != WINDOW_INPUT_LOST) {
        return 0;
    }
    focus = 0;
    a->selectable = 1;
    copy_key();
    struct window_packet skip = {.key = serial, .operation = WINDOW_COPY_SKIP};
    clipboard_receive(b->pid, &skip);
    if (!optional || source != a->pid || !clipboard_waiting()) {
        return 0;
    }
    clipboard_receive(a->pid, &skip);
    if (clipboard_waiting() || !available || strcmp(clip.text, text)) {
        return 0;
    }
    a->selectable = 0;
    copy_key();
    skip.key = serial;
    clipboard_receive(a->pid, &skip);
    if (available || source) {
        return 0;
    }
    for (int i = 0; i < 9; ++i) {
        copy_key();
        p.key = serial;
        transfer_chunk(&p, "abc", 3, 0);
        switch (i) {
            case 0: p.text[1] = 0; break;
            case 1: p.text[2] = '\n'; break;
            case 2: p.text[2] = (char)0xe4; break;
            case 3: p.height = UINT32_MAX; break;
            case 4: p.width = CLIPBOARD_LIMIT + 1U; break;
            case 5: p.x = UINT32_MAX; break;
            case 6: p.width = 0; break;
            case 7:
                transfer_chunk(&p, text, 100, 0);
                clipboard_receive(a->pid, &p);
                break;
            case 8:
                p.operation = WINDOW_FILE_DATA;
                p.text[0] = '/';
                break;
        }
        clipboard_receive(a->pid, &p);
        if (available || source || clip.used) {
            return 0;
        }
    }
    copy_key();
    a->pid = 11;
    clipboard_service();
    if (source) {
        return 0;
    }
    copy_key();
    clipboard_key(SCENE_KEY_V, SCENE_KEY_MODIFIER_CONTROL, 0);
    deadline = 0;
    clipboard_service();
    if (source || available || waiting || !a->overflow) {
        return 0;
    }
    *a = *b = (struct window){0};
    focus = -1;
    hint = 0;
    return 1;
}
#endif
