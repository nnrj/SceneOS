#include <clipboard.h>
#include <scene/keys.h>
#include <text_run.h>
#include <scene/utf8.h>

#define MIN_WIDTH 468U
#define MIN_HEIGHT 154U
_Static_assert((1920U - 36U) / FONT_ADVANCE(FONT_MIN) <= RUN_CAP, "A whole terminal row must fit");
#define BG style(0xff102536U, 0xff091524U)
#define TEXT 0xffe3edf0U
#define MINT style(0xff79e1c2U, 0xff93e4ffU)
#define LINE_BYTES 4096U

/* Original scalars stay in edit and history, even when display uses NFC. */
/* Store complete graphemes and explicit breaks, never the wrapping for
 * one particular window size. The ring is bounded even for endless pipes. */
#define TRANSCRIPT 16384U
struct output_cluster {
    uint32_t values[CLUSTER_LIMIT];
    unsigned count, cells;
    uint32_t color;
};
struct display_row {
    uint64_t start;
    unsigned count;
};
static struct output_cluster transcript[TRANSCRIPT];
static struct display_row layout[TRANSCRIPT + 2U];
static uint64_t oldest, past, scroll_start;
static struct grapheme output_state;
static uint32_t output_color = TEXT;
static unsigned client_width = TERMINAL_W, client_height = TERMINAL_H;
static struct font_metrics font;
static unsigned columns, rows;
static unsigned last_row, row, column, changed, view;
static int scrolling, reflow, clear_frame;
static uint32_t edit[LINE_BYTES];
/* History belongs to this Terminal process. Retain the unsubmitted edit
 * separately so Down past the newest command restores text and selection. */
#define HISTORY 32U
struct saved_line {
    uint32_t text[LINE_BYTES];
    size_t length, bytes, cursor, anchor;
};
static struct saved_line history[HISTORY], draft;
static unsigned history_next, history_size, recalled;
static size_t length;
static size_t cursor;
static size_t anchor;
static struct transfer incoming;
static struct file_drop dropped;

static size_t first_selected(void) {
    return anchor < cursor ? anchor : cursor;
}

static size_t past_selected(void) {
    return anchor < cursor ? cursor : anchor;
}
static size_t line_bytes;
static int rejected;
static int warning_visible;
static uint8_t command[LINE_BYTES];
static size_t queued;
static size_t sent;
static int input;
static int output;
static uint64_t shell;
static struct scene_utf8_stream decoder;

/* Map the visual cells of each committed row to original logical gaps.
 * A run item can span several cells or point in the opposite direction.
 * The edit uses scalar offsets, the transcript uses absolute ring indices. */
#define MAX_ROWS 64U
struct hit_row {
    unsigned used;
    uint16_t gap[RUN_CAP * 2U + 1U], offset[RUN_CAP * 2U];
};
static struct hit_row output_hits[MAX_ROWS], edit_hits;
static int tracking_edit, selecting;
static uint64_t mark, point;
static unsigned edit_origin;
static uint64_t selected_start(void) {
    return mark < point ? mark : point;
}

static uint64_t selected_end(void) {
    return mark < point ? point : mark;
}

static void clear_selection(void) {
    selecting = 0;
    if (point != mark) {
        clear_frame = 1;
    }
    mark = point = 0;
}

static void map_item(struct hit_row *hits, const struct run_item *item, unsigned before, unsigned after) {
    const unsigned col = item->column * 2U, span = item->cells * 2U;
    for (unsigned i = 0; i < span; ++i) {
        const int forward = (i >= item->cells) != ((item->level & 1U) != 0);
        hits->offset[col + i] = (uint16_t)before;
        hits->gap[col + i] = (uint16_t)(forward ? after : before);
    }
    if (col + span > hits->used) {
        hits->used = col + span;
        hits->gap[hits->used] = (uint16_t)((item->level & 1U) ? before : after);
    }
}

static unsigned hit_gap(const struct hit_row *hits, unsigned x) {
    const unsigned half = x * 2U / font.advance;
    return hits->gap[half < hits->used ? half : hits->used];
}

static struct output_cluster *at(uint64_t index) {
    return &transcript[index % TRANSCRIPT];
}

/* Word selection uses shell token characters, spaces and punctuation.
 * Expand across a visual wrap, stopping at an explicit line break. */
static int word_class(uint32_t c) {
    if (c == ' ' || c == 0x3000 || c == 0xa0) {
        return 0;
    }
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_') {
        return 1;
    }
    if (c < 128 || (c >= 0x2000 && c <= 0x206f) || (c >= 0x3001 && c <= 0x303f) ||
            (c >= 0xff01 && c <= 0xff0f) || (c >= 0xff1a && c <= 0xff20)) {
        return 2;
    }
    return 3;
}

static void expand_edit(unsigned x, int whole) {
    if (whole) {
        anchor = 0;
        cursor = length;
        return;
    }
    if (x * 2U / font.advance >= edit_hits.used) {
        return;
    }
    anchor = edit_hits.offset[x * 2U / font.advance];
    cursor = anchor + grapheme_next(edit + anchor, length - anchor);
    const int category = word_class(edit[anchor]);
    size_t start = 0;
    for (size_t i = 0; i < anchor;) {
        const size_t next = i + grapheme_next(edit + i, length - i);
        if (word_class(edit[i]) != category) {
            start = next;
        }
        i = next;
    }
    anchor = start;
    while (cursor < length && word_class(edit[cursor]) == category) {
        cursor += grapheme_next(edit + cursor, length - cursor);
    }
}

static void expand_output(unsigned x, unsigned y, int whole) {
    const struct display_row *line = &layout[view + y];
    if (!line->count || (!whole && x * 2U / font.advance >= output_hits[y].used)) {
        return;
    }
    mark = line->start + (whole ? 0 : output_hits[y].offset[x * 2U / font.advance]);
    point = mark + 1U;
    const int category = word_class(at(mark)->values[0]);
    while (mark > oldest && at(mark - 1U)->count &&
            (whole || word_class(at(mark - 1U)->values[0]) == category)) {
        --mark;
    }
    while (point < past && at(point)->count &&
            (whole || word_class(at(point)->values[0]) == category)) {
        ++point;
    }
}

static int select_text(const struct window_packet *event) {
    if (event->key == WINDOW_SELECT_CANCEL) {
        if (selecting) {
            clear_selection();
            anchor = cursor;
            return 1;
        }
        return 0;
    }
    const unsigned x = event->x < 18U ? 0 : event->x - 18U;
    unsigned y = event->y < 14U ? 0 : (event->y - 14U) / font.line;
    if (y > row) {
        y = row;
    }
    const int on_edit = !scrolling && y == row && x >= edit_origin;
    if (event->key == WINDOW_SELECT_START) {
        clear_selection();
        selecting = 1;
        tracking_edit = on_edit;
        anchor = cursor;
    } else if (!selecting) {
        return 0;
    }
    if (tracking_edit) {
        cursor = y < row || x < edit_origin ? 0 : hit_gap(&edit_hits, x - edit_origin);
        if (event->key == WINDOW_SELECT_START) {
            anchor = cursor;
        }
    } else {
        point = on_edit ? past + hit_gap(&edit_hits, x - edit_origin) :
            layout[view + y].start + hit_gap(&output_hits[y], x);
        if (event->key == WINDOW_SELECT_START) {
            mark = point;
        }
        clear_frame = 1;
    }
    if (event->key == WINDOW_SELECT_START && (event->width == 2 || event->width == 3)) {
        if (tracking_edit) {
            expand_edit(x - edit_origin, event->width == 3);
        } else {
            expand_output(x, y, event->width == 3);
        }
        selecting = 0;
    }
    if (event->key == WINDOW_SELECT_END) {
        selecting = 0;
    }
    return 1;
}

static void record(struct output_cluster c) {
    if (selected_end() > past || (point != mark && selected_start() <= oldest && past - oldest == TRANSCRIPT)) {
        clear_selection();
    }
    if (past - oldest == TRANSCRIPT) {
        ++oldest;
        clear_frame = 1;
    }
    *at(past++) = c;
    reflow = 1;
}

static void newline(void) {
    record((struct output_cluster){0});
    output_state = (struct grapheme){0};
    output_color = TEXT;
}

/* Preserve the last cluster across reads, including after a full row.
 * If an extension changes its width, reflow that entire cluster. */
static void append(uint32_t scalar) {
    if (scalar == '\n') {
        newline();
    } else if (scalar != '\r') {
        const uint32_t c = scalar >= 32 && scalar != 127 ? scalar : SCENE_UTF8_INVALID;
        struct output_cluster current = {.color = output_color};
        if (!grapheme_step(&output_state, c) && past > oldest && at(past - 1U)->count) {
            current = *at(--past);
            if (changed) {
                --changed;
            }
        }
        if (current.count < CLUSTER_LIMIT) {
            current.values[current.count++] = c;
        } else {
            current.count = CLUSTER_LIMIT + 1U;
        }
        current.cells = cluster_width(current.values, current.count);
        record(current);
    }
}

static void banner(const char *text, uint32_t color) {
    output_color = color;
    while (*text != 0) {
        append((uint8_t)*text++);
    }
    newline();
}

/* Break rows once per batch of pipe data. A position in the transcript
 * remains stable while reading older output or changing the window size. */
static void arrange(void) {
    const unsigned previous = view;
    last_row = column = 0;
    layout[0] = (struct display_row){oldest, 0};
    for (uint64_t index = oldest; index < past; ++index) {
        const struct output_cluster *c = at(index);
        /* A cluster wider than the entire row gets one replacement cell.
         * Leave the source intact for copying or reflow at a smaller size. */
        const unsigned width = c->cells > columns ? 1U : c->cells;
        if (!c->count || column + width > columns) {
            layout[++last_row] = (struct display_row){index + !c->count, 0};
            column = 0;
        }
        if (c->count) {
            ++layout[last_row].count;
            column += width;
        }
    }
    if (column == columns && length) {
        layout[++last_row] = (struct display_row){past, 0};
        column = 0;
    }
    view = last_row + 1U > rows ? last_row + 1U - rows : 0;
    if (scrolling) {
        while (view && layout[view].start > scroll_start) {
            --view;
        }
        scrolling = view + rows <= last_row;
    }
    if (previous != view || row > last_row - view) {
        clear_frame = 1;
    }
    row = scrolling ? rows - 1U : last_row - view;
    reflow = 0;
}

static int scroll_rows(int distance) {
    if (reflow) {
        arrange();
    }
    const unsigned bottom = last_row + 1U > rows ? last_row + 1U - rows : 0;
    const int target = (int)view - distance;
    const unsigned next = target < 0 ? 0 : target > (int)bottom ? bottom : (unsigned)target;
    if (next == view) {
        return 0;
    }
    view = next;
    scrolling = view < bottom;
    scroll_start = layout[view].start;
    clear_frame = 1;
    return 1;
}

static void paint_line(unsigned i) {
    const struct display_row *line = &layout[view + i];
    output_hits[i].used = 0;
    output_hits[i].gap[0] = 0;
    if (!line->count) {
        return;
    }
    const uint32_t color = at(line->start)->color;
    struct text_run run = {.font_height = font.height, .x = 18, .y = 14U + i * font.line,
        .color = (color == 0xff79e1c2U || color == 0xff93e4ffU) ? MINT : color};
    for (unsigned j = 0; j < line->count; ++j) {
        const struct output_cluster *cluster = at(line->start + j);
        run_add(&run, cluster->values, cluster->cells > columns ? 0 : cluster->count,
            cluster->cells);
        run.items[j].selected = line->start + j >= selected_start() && line->start + j < selected_end();
    }
    run_flush(&run);
    for (unsigned j = 0; j < run.count; ++j) {
        map_item(&output_hits[i], &run.items[j], j, j + 1U);
    }
}

static void paint_edit(void) {
    static uint8_t widths[LINE_BYTES];
    static uint8_t replacement[LINE_BYTES];
    const unsigned available = columns - column;
    size_t start = 0;
    unsigned left = 0;
    for (size_t i = 0; i < length;) {
        const size_t n = grapheme_next(edit + i, length - i);
        const unsigned span = cluster_width(edit + i, n);
        replacement[i] = span > available;
        widths[i] = replacement[i] ? 1 : (uint8_t)span;
        memset(widths + i + 1, 0, n - 1);
        if (i < cursor) {
            left += widths[i];
        }
        i += n;
    }
    while (start < cursor && left >= available) {
        left -= widths[start++];
    }
    while (start < cursor && !widths[start]) {
        ++start;
    }
    unsigned visible = 0;
    size_t end = start;
    while (end < length && visible + widths[end] <= available) {
        visible += widths[end++];
    }
    edit_origin = column * font.advance;
    unsigned offsets[RUN_CAP + 1U];
    struct text_run run = {.font_height = font.height, .x = 18U + edit_origin, .y = 14U + row * font.line, .color = MINT};
    unsigned gap = 0;
    for (size_t i = start; i < end;) {
        size_t next = i + 1;
        while (next < end && !widths[next]) {
            ++next;
        }
        offsets[run.count] = (unsigned)i;
        run_add(&run, edit + i, replacement[i] ? 0 : next - i, widths[i]);
        run.items[run.count - 1U].selected = (i >= first_selected() && i < past_selected()) ||
            (past + i >= selected_start() && past + i < selected_end());
        gap += i < cursor;
        i = next;
    }
    run_flush(&run);
    edit_hits.used = 0;
    edit_hits.gap[0] = (uint16_t)start;
    offsets[run.count] = (unsigned)end;
    for (unsigned j = 0; j < run.count; ++j) {
        map_item(&edit_hits, &run.items[j], offsets[j], offsets[j + 1U]);
    }
    left = run_caret(&run, gap);
    window_fill(18U + (column + left) * font.advance, 14U + font.height + row * font.line,
        font.advance - 2U, 2, MINT);
}

static void paint(void) {
    if (reflow || (column == columns && length) ||
            (!length && last_row && layout[last_row].start == past && past && at(past - 1U)->count)) {
        arrange();
    }
    if (clear_frame) {
        changed = warning_visible = 0;
        window_fill(0, 0, client_width, client_height, BG);
        clear_frame = 0;
    } else {
        const unsigned top = 14U + changed * font.line;
        window_fill(0, top, client_width, (row - changed + 1U) * font.line, BG);
    }
    for (unsigned i = changed; i <= row; ++i) {
        paint_line(i);
    }
    if (scrolling) {
        const unsigned rail = client_height - 28U;
        unsigned thumb = rail * rows / (last_row + 1U);
        if (thumb < 18U) {
            thumb = 18U;
        }
        const unsigned y = (rail - thumb) * view / (last_row + 1U - rows);
        window_fill(client_width - 12U, 14, 4, rail, 0xff274354);
        window_fill(client_width - 12U, 14U + y, 4, thumb, MINT);
    } else {
        paint_edit();
    }
    if (rejected != warning_visible) {
        window_fill(0, client_height - 19U, client_width, 19, BG);
        if (rejected) {
            window_text(18, client_height - 18U, "Input rejected. Esc to clear line.", 2, 0xffffb699);
        }
        warning_visible = rejected;
    }
    if (!rejected && font.height != FONT_DEFAULT) {
        char size[] = "00 px";
        size[0] = (char)('0' + font.height / 10U);
        size[1] = (char)('0' + font.height % 10U);
        window_fill(client_width - 88U, client_height - 19U, 70, 19, BG);
        window_text(client_width - 80U, client_height - 18U, size, 2, 0xff97b9cb);
    }
    window_control(WINDOW_COMMIT);
    changed = row;
}

static size_t encoded_size(uint32_t scalar) {
    uint8_t bytes[4];
    return scene_text_input_encode_utf8(scalar, bytes, sizeof(bytes));
}

static size_t selected_bytes(void) {
    size_t bytes = 0;
    for (size_t i = first_selected(); i < past_selected(); ++i) {
        bytes += encoded_size(edit[i]);
    }
    return bytes;
}

static void remove_selection(void) {
    const size_t first = first_selected();
    const size_t end = past_selected();
    if (first < end) {
        line_bytes -= selected_bytes();
        memmove(edit + first, edit + end, (length - end) * sizeof(*edit));
        length -= end - first;
        cursor = anchor = first;
    }
}

/* The session clipboard accepts a single printable UTF-8 line. Preserve
 * soft wraps verbatim. Separate physical command lines with a space so a
 * paste can never submit input. Reject the whole copy on overflow. */
static int selected_output(char *text) {
    size_t bytes = 0;
    const uint64_t end = selected_end();
    if (selected_start() < oldest || end > past + length) {
        return 0;
    }
    for (uint64_t index = selected_start(); index < end; ++index) {
        const struct output_cluster *c = index < past ? at(index) : 0;
        if (c && c->count > CLUSTER_LIMIT) {
            return 0;
        }
        const unsigned n = c && c->count ? c->count : 1;
        for (unsigned j = 0; j < n; ++j) {
            const uint32_t scalar = !c ? edit[index - past] : c->count ? c->values[j] : ' ';
            const size_t size = scene_text_input_encode_utf8(scalar, (uint8_t *)text + bytes,
                LINE_BYTES - bytes - 1U);
            if (!size) {
                return 0;
            }
            bytes += size;
        }
    }
    text[bytes] = 0;
    return bytes != 0;
}

static void copy_edit(const struct window_packet *event) {
    char text[LINE_BYTES];
    if (point != mark) {
        clipboard_reply(event, selected_output(text) ? text : 0);
        return;
    }
    size_t bytes = 0;
    const size_t end = cursor == anchor ? length : past_selected();
    for (size_t i = cursor == anchor ? 0 : first_selected(); i < end; ++i) {
        bytes += scene_text_input_encode_utf8(edit[i], (uint8_t *)text + bytes,
            sizeof(text) - bytes - 1U);
    }
    text[bytes] = 0;
    clipboard_reply(event, rejected ? 0 : text);
}

static void save_line(struct saved_line *line) {
    memcpy(line->text, edit, length * sizeof(*edit));
    line->length = length;
    line->bytes = line_bytes;
    line->cursor = cursor;
    line->anchor = anchor;
}

static void remember(void) {
    recalled = 0;
    if (length) {
        save_line(&history[history_next]);
        history_next = (history_next + 1U) % HISTORY;
        if (history_size < HISTORY) {
            ++history_size;
        }
    }
}

static void recall(int older) {
    if (older) {
        if (recalled == history_size) {
            return;
        }
        if (!recalled) {
            save_line(&draft);
        }
        ++recalled;
    } else if (recalled) {
        --recalled;
    } else {
        return;
    }
    const struct saved_line *line = recalled ?
        &history[(history_next + HISTORY - recalled) % HISTORY] : &draft;
    length = line->length;
    line_bytes = line->bytes;
    cursor = recalled ? length : line->cursor;
    anchor = recalled ? length : line->anchor;
    memcpy(edit, line->text, length * sizeof(*edit));
}

static void edit_key(uint32_t key, int extend) {
    if (rejected && key != 27 && key != 3) {
        return;
    }
    if (key == 1) {
        anchor = 0;
        cursor = length;
        return;
    }
    if (key == SCENE_SPECIAL_HOME || key == SCENE_SPECIAL_END ||
            key == SCENE_SPECIAL_LEFT || key == SCENE_SPECIAL_RIGHT) {
        if (key == SCENE_SPECIAL_HOME || key == SCENE_SPECIAL_END) {
            cursor = key == SCENE_SPECIAL_HOME ? 0 : length;
        } else if (!extend && cursor != anchor) {
            cursor = key == SCENE_SPECIAL_LEFT ? first_selected() : past_selected();
        } else if (key == SCENE_SPECIAL_LEFT && cursor) {
            cursor = grapheme_previous(edit, cursor);
        } else if (key == SCENE_SPECIAL_RIGHT && cursor < length) {
            cursor += grapheme_next(edit + cursor, length - cursor);
        }
        if (!extend) {
            anchor = cursor;
        }
        return;
    }
    if (key == '\n') {
        remember();
        for (size_t i = 0; i < length; ++i) {
            append(edit[i]);
            queued += scene_text_input_encode_utf8(edit[i], command + queued,
                sizeof(command) - queued - 1U);
        }
        newline();
        command[queued++] = '\n';
        sent = 0;
        line_bytes = length = cursor = 0;
    } else if ((key == '\b' || key == SCENE_SPECIAL_DELETE) && anchor != cursor) {
        remove_selection();
    } else if ((key == '\b' && cursor != 0) ||
               (key == SCENE_SPECIAL_DELETE && cursor < length)) {
        anchor = key == '\b' ? grapheme_previous(edit, cursor) :
            cursor + grapheme_next(edit + cursor, length - cursor);
        remove_selection();
    } else if (key == SCENE_SPECIAL_UP || key == SCENE_SPECIAL_DOWN) {
        recall(key == SCENE_SPECIAL_UP);
        return;
    } else if (key == 3 || key == 27) {
        recalled = 0;
        length = cursor = line_bytes = 0;
        rejected = 0;
    } else if (key >= 32 && key != 127) {
        const size_t size = encoded_size(key);
        if (size == 0) {
            return;
        }
        if (line_bytes - selected_bytes() + size >= sizeof(command)) {
            rejected = 1;
            return;
        }
        remove_selection();
        memmove(edit + cursor + 1U, edit + cursor, (length - cursor) * sizeof(*edit));
        edit[cursor++] = key;
        ++length;
        line_bytes += size;
    }
    anchor = cursor = grapheme_ceil(edit, length, cursor);
}

/* Reject the whole commit on invalid UTF-8, control characters or a full
 * line. An IME cannot synthesize Enter or a terminal editing action. */
static int insert_text(const char *text, size_t capacity) {
    struct scene_utf8_stream stream = {0};
    static uint32_t scalars[LINE_BYTES];
    if (capacity > LINE_BYTES) {
        return 0;
    }
    size_t count = 0;
    size_t bytes = 0;
    while (bytes < capacity && text[bytes]) {
        uint32_t decoded[2];
        const size_t n = scene_utf8_feed(&stream, (uint8_t)text[bytes++], decoded);
        if (n != 0) {
            if (n != 1U || decoded[0] == SCENE_UTF8_INVALID || decoded[0] < 32U ||
                (decoded[0] >= 127U && decoded[0] < 160U)) {
                return 0;
            }
            scalars[count++] = decoded[0];
        }
    }
    if (!count || bytes == capacity || stream.remaining ||
        bytes + line_bytes - selected_bytes() >= sizeof(command)) {
        return 0;
    }
    remove_selection();
    memmove(edit + cursor + count, edit + cursor, (length - cursor) * sizeof(*edit));
    memcpy(edit + cursor, scalars, count * sizeof(*edit));
    length += count;
    anchor = cursor = grapheme_ceil(edit, length, cursor + count);
    line_bytes += bytes;
    return 1;
}

/* Insert exactly one shell word at an unquoted argument boundary. Reject
 * ambiguous quote contexts, including a backslash before the selection. */
static int drop_path(const char *path) {
    const size_t pos = first_selected();
    const size_t end = past_selected();
    uint32_t quote = 0;
    int boundary = 1;
    for (size_t i = 0; i < pos; ++i) {
        const uint32_t c = edit[i];
        if (c == '\\' && quote != '\'') {
            if (++i == pos) {
                return 0;
            }
            boundary = 0;
        } else if (quote && quote == c) {
            quote = 0;
            boundary = 0;
        } else if (!quote && (c == '\'' || c == '"')) {
            quote = c;
        } else {
            boundary = c == ' ' || c == '|' || c == '<' || c == '>';
        }
    }
    if (quote) {
        return 0;
    }
    char word[SCENE_PATH_CAP * 2U + 4U];
    size_t n = 0;
    if (!boundary) {
        word[n++] = ' ';
    }
    word[n++] = '"';
    for (size_t i = 0; path[i]; ++i) {
        if (path[i] == '"' || path[i] == '\\') {
            word[n++] = '\\';
        }
        word[n++] = path[i];
    }
    word[n++] = '"';
    if (end < length && edit[end] != ' ') {
        word[n++] = ' ';
    }
    word[n] = 0;
    return insert_text(word, sizeof(word));
}

static void set_font(unsigned height) {
    font = font_metrics(height);
    columns = (client_width - 36U) / font.advance;
    rows = (client_height - 34U) / font.line;
    if (!rows || rows > MAX_ROWS || columns < 20U || columns > RUN_CAP) {
        _Exit(5);
    }
    selecting = 0;
    clear_frame = reflow = 1;
}

static int edit_event(const struct window_packet *event) {
    if (event->operation == WINDOW_SELECT) {
        return select_text(event);
    }
    if (event->operation == WINDOW_ZOOM) {
        const unsigned height = event->key == WINDOW_ZOOM_IN ? font.height + FONT_STEP :
            event->key == WINDOW_ZOOM_OUT ? font.height - FONT_STEP : FONT_DEFAULT;
        if (!font_valid(height) || height == font.height) {
            return 0;
        }
        set_font(height);
        return 1;
    }
    if (event->operation == WINDOW_RESIZE) {
        client_width = event->width;
        client_height = event->height;
        set_font(font.height);
        window_resize_ack(event);
        return 1;
    }
    if (event->operation == WINDOW_THEME) {
        clear_frame = 1;
        return 1;
    }
    if (event->operation == WINDOW_POINTER && event->pointer.wheel) {
        const int wheel = event->pointer.wheel;
        return scroll_rows(wheel > 32 ? 96 : wheel < -32 ? -96 : 3 * wheel);
    }
    if (event->operation == WINDOW_KEY &&
            (event->key == SCENE_SPECIAL_PAGE_UP || event->key == SCENE_SPECIAL_PAGE_DOWN)) {
        const int page = (int)rows - 1;
        return scroll_rows(event->key == SCENE_SPECIAL_PAGE_UP ? page : -page);
    }
    if (event->operation == WINDOW_COPY) {
        if (event->x && cursor == anchor && point == mark) {
            struct window_packet skip = {.operation = WINDOW_COPY_SKIP, .key = event->key};
            window_send(&skip);
            edit_key(3, 0);
            scrolling = 0;
            clear_frame = reflow = 1;
            return 1;
        }
        copy_edit(event);
        if (event->x) {
            clear_selection();
            anchor = cursor;
            return 1;
        }
        return 0;
    }
    if (event->operation == WINDOW_KEY && event->key == 27 && point != mark) {
        clear_selection();
        return 1;
    }
    if (event->operation == WINDOW_KEY || event->operation == WINDOW_INSERT ||
            event->operation == WINDOW_PASTE || event->operation == WINDOW_DROP ||
            event->operation == WINDOW_INPUT_LOST) {
        clear_selection();
        if (scrolling) {
            scrolling = 0;
            clear_frame = reflow = 1;
        }
    }
    if (event->operation == WINDOW_INPUT_LOST) {
        incoming.used = 0;
        dropped.token = 0;
        edit_key(27, 0);
    } else if (event->operation == WINDOW_DROP || event->operation == WINDOW_DROP_DATA) {
        const int result = drop_receive(&dropped, event);
        if (!result) {
            return 0;
        }
        rejected = rejected || result < 0 || fs_revision() != dropped.revision ||
            !drop_path(dropped.path.text);
    } else if (event->operation == WINDOW_PASTE) {
        const int result = transfer_append(&incoming, event);
        if (!result) {
            return 0;
        }
        rejected = rejected || result < 0 || !insert_text(incoming.text, sizeof(incoming.text));
    } else if (event->operation == WINDOW_KEY) {
        edit_key(event->key, (event->x & SCENE_KEY_MODIFIER_SHIFT) != 0);
    } else if (event->operation == WINDOW_INSERT) {
        rejected = rejected || !insert_text(event->text, sizeof(event->text));
    } else {
        return 0;
    }
    return 1;
}

#if defined(SCENEOS_PROGRAM_SELF_TEST)
static int edit_test(void) {
    const struct window_packet han = {.operation = WINDOW_INSERT, .text = "\xe4\xbd\xa0"};
    for (size_t i = 0; i < LINE_BYTES - 4U; ++i) {
        edit_key('a', 0);
    }
    if (!edit_event(&han) || rejected || line_bytes != LINE_BYTES - 1U) {
        return 0;
    }
    edit_key('x', 0);
    edit_key('\n', 0);
    if (!rejected || queued || history_size) {
        return 0;
    }
    edit_key(27, 0);
    for (size_t i = 0; i < LINE_BYTES - 3U; ++i) {
        edit_key('b', 0);
    }
    edit_event(&han);
    edit_key('\n', 0);
    if (!rejected || queued || history_size || line_bytes != LINE_BYTES - 3U) {
        return 0;
    }
    edit_event(&(struct window_packet){.operation = WINDOW_INPUT_LOST});
    edit_key('x', 0);
    edit_event(&(struct window_packet){.operation = WINDOW_INPUT_LOST});
    if (rejected || length || cursor || line_bytes || queued) {
        return 0;
    }
    edit_key('x', 0);
    edit_event(&han);
    edit_key(SCENE_SPECIAL_LEFT, 1);
    if (selected_bytes() != 3 || !insert_text("ab", 3) || cursor != anchor ||
        length != 3 || line_bytes != 3 || edit[0] != 'x' || edit[1] != 'a' || edit[2] != 'b') {
        return 0;
    }
    edit_key(1, 0);
    edit_key(SCENE_SPECIAL_DELETE, 0);
    if (length || line_bytes || cursor || anchor || !drop_path("/a b'c") ||
        line_bytes != 8 || edit[0] != '"' || edit[7] != '"' || queued) {
        return 0;
    }
    edit_key(27, 0);
    edit_key('"', 0);
    if (drop_path("/a") || length != 1) {
        return 0;
    }
    edit_key(27, 0);
    /* Splicing a joiner between two existing pictographs must leave the
     * caret at the new boundary, even before the next repaint. */
    edit_key(0x1f680, 0);
    edit_key(0x1f680, 0);
    edit_key(SCENE_SPECIAL_LEFT, 0);
    edit_key(0x200d, 0);
    if (cursor != 3 || anchor != cursor || line_bytes != 11) {
        return 0;
    }
    edit_key('\b', 0);
    if (line_bytes || cursor || length) {
        return 0;
    }
    edit_key('e', 0);
    for (unsigned i = 0; i < 128; ++i) {
        edit_key(0x301, 0);
    }
    edit_key(SCENE_SPECIAL_LEFT, 1);
    if (selected_bytes() != 257 || cluster_width(edit, length) != 1 || cursor) {
        return 0;
    }
    edit_key(SCENE_SPECIAL_DELETE, 0);
    if (line_bytes || length || cursor || anchor) {
        return 0;
    }
    for (uint32_t i = 0; i < HISTORY + 2U; ++i) {
        edit_key(0x4e00U + i, 0);
        remember();
        edit_key(27, 0);
    }
    edit_key('a', 0);
    edit_key('b', 0);
    edit_key(SCENE_SPECIAL_LEFT, 1);
    for (unsigned i = 0; i <= HISTORY; ++i) {
        recall(1);
    }
    if (history_size != HISTORY || length != 1 || line_bytes != 3 || edit[0] != 0x4e02U) {
        return 0;
    }
    for (unsigned i = 0; i < HISTORY; ++i) {
        recall(0);
    }
    if (recalled || selected_bytes() != 1 || length != 2 || cursor != 1 || anchor != 2 ||
            edit[0] != 'a' || edit[1] != 'b') {
        return 0;
    }
    history_size = history_next = 0;
    edit_key(27, 0);
    for (unsigned i = 0; i < columns - 2; ++i) {
        append('a');
    }
    append(0x1f680);
    append(0x200d);
    arrange();
    if (column != columns || row) {
        return 0;
    }
    append(0x1f680);
    arrange();
    if (column != 4 || row != 1 || layout[0].count != columns - 2U ||
        layout[1].count != 1 || at(layout[1].start)->count != 3) {
        return 0;
    }
    columns = 80;
    arrange();
    if (column != 50 || row || layout[0].count != 47) {
        return 0;
    }
    for (unsigned i = 0; i < TRANSCRIPT; ++i) {
        newline();
    }
    arrange();
    if (last_row != TRANSCRIPT || oldest != 47 || !scroll_rows(6) || !scrolling ||
            !scroll_rows(-6) || scrolling) {
        return 0;
    }
    static char check[LINE_BYTES];
    mark = oldest;
    point = oldest + CLIPBOARD_LIMIT;
    if (!selected_output(check) || strlen(check) != CLIPBOARD_LIMIT) {
        return 0;
    }
    ++point;
    if (selected_output(check)) {
        return 0;
    }
    clear_selection();
    oldest = past = 0;
    columns = 48;
    arrange();
    output_state = (struct grapheme){0};
    return 1;
}
#endif

static int start_shell(void) {
    int in[2], out[2];
    if (pipe(in) != 0 || pipe(out) != 0 || dup2(out[1], 2) != 2) {
        return -1;
    }
    const char *args[] = {"/bin/sh"};
    const int64_t child = spawn_io(1, args, in[0], out[1]);
    close(in[0]);
    close(out[1]);
    close(2);
    if (child < 0) {
        return -1;
    }
    input = in[1];
    output = out[0];
    shell = (uint64_t)child;
    return 0;
}

int main(void) {
    if (window_register_min(TERMINAL_W, TERMINAL_H, WINDOW_ACCEPT_TEXT | WINDOW_CLIPBOARD |
            WINDOW_DROP_TARGET | WINDOW_THEMED | WINDOW_RESIZABLE | WINDOW_SELECTABLE | WINDOW_ZOOMABLE,
            MIN_WIDTH, MIN_HEIGHT) < 0) {
        puts("Open Terminal from the taskbar.");
        return 1;
    }
    if (!cells_init()) {
        return 1;
    }
    set_font(FONT_DEFAULT);
#if defined(SCENEOS_PROGRAM_SELF_TEST)
    if (!edit_test()) {
        return 4;
    }
    puts("Terminal rejected incomplete input: verified");
#endif
    if (start_shell() != 0) {
        return 1;
    }
    clear_frame = 1;
    banner("SceneOS  /  Shell", MINT);
    banner("Type help for commands. Try ls /bin", 0xffa7c3d2);
    newline();
    int dirty = 1;
    int closing = 0;
    for (;;) {
        struct window_packet event;
        int got = 0;
        if (queued == 0) {
            got = window_event(&event, dirty ? 0 : now_ns() + 12000000U);
        }
        if (got < 0) {
            return 2;
        }
        if (got != 0 && !closing) {
            if (event.operation == WINDOW_CLOSE ||
                (event.operation == WINDOW_KEY && event.key == 4)) {
                close(input);
                closing = 1;
            } else {
                dirty |= edit_event(&event);
            }
        }
        /* The terminal is the only input writer. A single write after POLL_WRITE
         * can be short. Drain output before retrying to avoid a pipe cycle. */
        if (queued != 0) {
            const int state = pollfd(input);
            if (state < 0 || (state & (int)SCENE_POLL_HUP) != 0) {
                queued = 0;
            } else if ((state & (int)SCENE_POLL_WRITE) != 0) {
                const int64_t n = write(input, command + sent, queued);
                if (n <= 0) {
                    queued = 0;
                } else {
                    queued -= (size_t)n;
                    sent += (size_t)n;
                }
            }
            if (queued != 0) {
                (void)scene_call(SCENE_SYS_YIELD, 0, 0, 0, 0);
            }
        }
        int flags = pollfd(output);
        for (int batch = 0; batch < 8 && (flags & (int)SCENE_POLL_READ) != 0; ++batch) {
            char bytes[512];
            const int64_t n = read(output, bytes, sizeof(bytes));
            if (n <= 0) {
                break;
            }
            for (int64_t i = 0; i < n; ++i) {
                uint32_t scalars[2];
                const size_t count = scene_utf8_feed(&decoder, (uint8_t)bytes[i], scalars);
                for (size_t j = 0; j < count; ++j) {
                    append(scalars[j]);
                }
            }
            dirty = 1;
            flags = pollfd(output);
        }
        if ((flags & (int)(SCENE_POLL_HUP | SCENE_POLL_READ)) == (int)SCENE_POLL_HUP) {
            uint32_t tail[2];
            if (scene_utf8_finish(&decoder, tail) != 0) {
                append(tail[0]);
                paint();
            }
            struct scene_exit_status status;
            if (waitpid(shell, &status) == (int64_t)shell && status.fault == 0) {
                puts("Terminal reaped shell");
                return 0;
            }
            return 3;
        }
        if (dirty) {
            paint();
            dirty = 0;
        }
    }
}
