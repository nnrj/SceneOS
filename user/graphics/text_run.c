#include <text_run.h>
#include <scene/utf8.h>

void run_flush(struct text_run *run) {
    if (run->used) {
        run->text[run->used] = 0;
        window_text(run->x, run->y, run->text, 2, run->color);
        run->x += run->cells * 12U;
        run->used = run->cells = 0;
    }
}

void run_add(struct text_run *run, const uint32_t *text, size_t length, unsigned cells) {
    uint8_t bytes[CLUSTER_LIMIT * 4U];
    _Static_assert(sizeof(bytes) < sizeof(run->text), "Cluster must fit one TEXT packet");
    size_t n = 0;
    if (length > CLUSTER_LIMIT) {
        n = scene_text_input_encode_utf8(SCENE_UTF8_INVALID, bytes, sizeof(bytes));
    } else {
        for (size_t i = 0; i < length; ++i) {
            n += scene_text_input_encode_utf8(text[i], bytes + n, sizeof(bytes) - n);
        }
    }
    if (run->used + n >= sizeof(run->text)) {
        run_flush(run);
    }
    memcpy(run->text + run->used, bytes, n);
    run->used += (unsigned)n;
    run->cells += cells;
}
