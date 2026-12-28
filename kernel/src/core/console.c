#include <scene/abi.h>
#include <scene/arch.h>
#include <scene/console.h>
#include <scene/serial.h>
#include <scene/thread.h>
#include <scene/utf8.h>

/* COM1 and its users currently run on the BSP. Producers and wait predicates
 * access the ring with IF clear. The editor belongs to one reader at a time,
 * including across sleeps, and is never touched by an interrupt handler. */
static uint8_t ring[8192];
static size_t head, count;
static bool active, lost, busy;
static struct scene_wait_queue readable, readers;

static struct {
    uint8_t data[4096];
    size_t used, offset;
    bool complete, skip_lf, discard;
    size_t prefix;
    struct scene_utf8_stream utf8;
} line;

static void receive(int value) {
    if (value < 0 || count == sizeof(ring)) {
        /* No suffix after missing bytes may become a new command. Flush
         * queued bytes, then require a fresh line boundary in the editor. */
        lost = true;
        count = 0;
    } else {
        ring[(head + count) % sizeof(ring)] = (uint8_t)value;
        ++count;
    }
    (void)scene_wait_queue_wake_one(&readable);
}

bool scene_console_start(void) {
    if (active) {
        return true;
    }
    active = scene_serial_receive(receive);
    return active;
}

static bool claim(void *unused) {
    (void)unused;
    if (busy) {
        return false;
    }
    busy = true;
    return true;
}

static bool take_byte(void *context) {
    int *byte = context;
    if (lost) {
        lost = false;
        *byte = -1;
    } else if (count != 0) {
        *byte = ring[head];
        head = (head + 1U) % sizeof(ring);
        --count;
    } else {
        return false;
    }
    return true;
}

static void erase(void) {
    if (line.used == 0) {
        return;
    }
    do {
        --line.used;
    } while (line.used != 0 && (line.data[line.used] & 0xc0U) == 0x80U);
    scene_serial_write("\b \b");
}

static int edit(void) {
    while (!line.complete) {
        int byte;
        if (!scene_thread_wait(&readable, take_byte, &byte)) {
            return -SCENE_ECANCELED;
        }
        const bool skip = line.skip_lf && byte == '\n';
        line.skip_lf = false;
        if (skip) {
            continue;
        }
        if (byte == '\r' || byte == '\n' || byte == 3 || byte == 4) {
            line.skip_lf = byte == '\r';
            if (byte == 3) {
                line.used = 0;
                scene_serial_write("^C");
            }
            scene_serial_write("\n");
            if (line.discard || line.prefix != 0) {
                line.discard = false;
                line.utf8.remaining = 0;
                line.prefix = 0;
                line.used = 0;
                return -SCENE_EIO;
            }
            if (byte != 4 || line.used != 0) {
                line.data[line.used++] = '\n';
            }
            line.complete = true;
        } else if (line.discard) {
            continue;
        } else if (byte == 8 || byte == 127 || byte == 21) {
            if (line.prefix == 0) {
                erase();
            } else {
                line.utf8.remaining = 0;
                line.prefix = 0;
            }
            if (byte == 21) {
                while (line.used != 0) {
                    erase();
                }
            }
        } else if ((byte < 32 && byte != '\t') || line.used + line.prefix == sizeof(line.data) - 1U) {
            line.discard = true;
        } else {
            line.data[line.used + line.prefix++] = (uint8_t)byte;
            uint32_t out[2];
            const size_t n = scene_utf8_feed(&line.utf8, (uint8_t)byte, out);
            if (n == 0) {
                continue;
            }
            /* The shared decoder also emits U+FFFD for malformed sequences.
             * Accept the real replacement character only in its UTF-8 form. */
            if (n != 1 || (out[0] == SCENE_UTF8_INVALID &&
                (line.prefix != 3 || line.data[line.used] != 0xefU ||
                line.data[line.used + 1U] != 0xbfU || byte != 0xbd))) {
                line.discard = true;
                continue;
            }
            for (size_t i = 0; i < line.prefix; ++i) {
                scene_serial_write_char((char)line.data[line.used++]);
            }
            line.prefix = 0;
        }
    }
    return 0;
}

int64_t scene_console_read(uintptr_t address, size_t size) {
    if (size == 0) {
        return 0;
    }
    if (!active) {
        return -SCENE_EAGAIN;
    }
    if (!scene_thread_wait(&readers, claim, 0)) {
        return -SCENE_ECANCELED;
    }
    int64_t result = edit();
    if (result == 0) {
        const size_t available = line.used - line.offset;
        const size_t n = size < available ? size : available;
        if (n != 0 && !scene_space_write(scene_space_current(), address,
                line.data + line.offset, n)) {
            result = -SCENE_EFAULT;
        } else {
            result = (int64_t)n;
            line.offset += n;
            if (line.offset == line.used) {
                line.offset = line.used = 0;
                line.complete = false;
            }
        }
    }
    const uint64_t state = scene_arch_interrupts_save();
    busy = false;
    (void)scene_wait_queue_wake_one(&readers);
    scene_arch_interrupts_restore(state);
    return result;
}
