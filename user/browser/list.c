#include "browser.h"
#include <path_tool.h>

/* LIST_EX returns one logical name or the end marker. Bracket the end and
 * bisect instead of fetching metadata for the entire directory. Reuse this
 * extent only while the path and filesystem revision still match. */
static int extent(unsigned lo, unsigned *total) {
    char name[SCENE_FILENAME_CAP];
    unsigned hi = ROWS;
    for (;;) {
        const int rc = listdir_ex(".", hi, name, sizeof(name));
        if (rc < 0) {
            return rc;
        }
        if (!rc) {
            break;
        }
        if (hi >= UINT32_MAX / 2U) {
            return -SCENE_EFBIG;
        }
        lo = hi + 1;
        hi *= 2U;
    }
    while (lo < hi) {
        const unsigned mid = lo + (hi - lo) / 2U;
        const int rc = listdir_ex(".", mid, name, sizeof(name));
        if (rc < 0) {
            return rc;
        }
        if (rc) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    *total = lo;
    return 0;
}

static int read_entry(unsigned index, struct entry *entry) {
    const int rc = listdir_ex(".", index, entry->name, sizeof(entry->name));
    return rc > 0 ? stat(entry->name, &entry->info) : rc < 0 ? rc : -SCENE_EAGAIN;
}

static unsigned limit(unsigned first, unsigned total) {
    const unsigned last = total > ROWS ? total - ROWS : 0;
    return first > last ? last : first;
}

/* Stage the whole viewport. A failed read must leave the old selection
 * and pick map paired with the old pixels. Never refresh implicitly when
 * a different process changes the directory under a scrollbar drag. */
int scroll_directory(struct browser *b, unsigned first) {
    first = limit(first, b->total);
    if (b->first == first) {
        return 0;
    }
    if (b->revision < 0 || fs_revision() != b->revision) {
        return -SCENE_EAGAIN;
    }
    struct entry rows[ROWS];
    for (unsigned i = 0; i < b->count; ++i) {
        const unsigned index = first + i;
        if (index >= b->first && index - b->first < b->count) {
            rows[i] = b->rows[index - b->first];
        } else {
            const int error = read_entry(index, &rows[i]);
            if (error) {
                return error;
            }
        }
    }
    if (b->revision != fs_revision()) {
        return -SCENE_EAGAIN;
    }
    memcpy(b->rows, rows, b->count * sizeof(rows[0]));
    b->first = first;
    b->hot_row = 0;
    return 0;
}

int read_directory(struct browser *b, unsigned first, unsigned selected) {
    const int64_t revision = fs_revision();
    if (revision < 0) {
        return (int)revision;
    }
    struct scene_stat dir;
    int error = getcwd(b->path, sizeof(b->path));
    if (error < 0 || (error = stat(".", &dir))) {
        return error;
    }
    b->writable = !(dir.flags & SCENE_FILE_READ_ONLY);
    /* Most folders fit in the first viewport. A single pass suffices
     * in that case, with no separate search for the end. */
    unsigned loaded = 0;
    if (!first) {
        for (; loaded < ROWS; ++loaded) {
            struct entry *entry = &b->rows[loaded];
            const int rc = listdir_ex(".", loaded, entry->name, sizeof(entry->name));
            if (rc < 0) {
                return rc;
            }
            if (!rc) {
                break;
            }
            if ((error = stat(entry->name, &entry->info))) {
                return error;
            }
        }
    }
    if (!first && loaded < ROWS) {
        b->total = loaded;
    } else if ((error = extent(loaded, &b->total))) {
        return error;
    }
    b->first = limit(first, b->total);
    b->count = b->total > ROWS ? ROWS : b->total;
    b->selected = !b->total ? 0 : selected >= b->total ? b->total - 1U : selected;
    for (unsigned i = b->first ? 0 : loaded; i < b->count; ++i) {
        error = read_entry(b->first + i, &b->rows[i]);
        if (error) {
            return error;
        }
    }
    if (selection_visible(b)) {
        b->choice = b->rows[b->selected - b->first];
    } else if (b->total) {
        error = read_entry(b->selected, &b->choice);
        if (error) {
            return error;
        }
    } else {
        b->choice = (struct entry){0};
    }
    if (fs_revision() != revision) {
        return -SCENE_EAGAIN;
    }
    b->revision = revision;
    return 0;
}

void select_item(struct browser *b, unsigned index) {
    if (!b->total) {
        return;
    }
    if (index >= b->total) {
        index = b->total - 1U;
    }
    unsigned first = b->first;
    if (index < first) {
        first = index;
    } else if (index - first >= ROWS) {
        first = index - ROWS + 1U;
    }
    const int error = scroll_directory(b, first);
    if (error) {
        b->notice = path_reason(error);
        b->error = error;
        return;
    }
    b->selected = index;
    b->choice = b->rows[index - b->first];
    b->notice = 0;
    b->error = 0;
}
