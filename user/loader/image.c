#include "image.h"

struct header {
    uint8_t ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t size, phsize, count, shsize, shcount, names;
};

_Static_assert(sizeof(struct header) == 64 && sizeof(struct segment) == 56, "ELF64 layout");

static uint64_t down(uint64_t x) {
    return x & ~(PAGE - 1);
}

static uint64_t end(const struct segment *s) {
    return down(s->address + s->memsz + PAGE - 1);
}

static bool inside(uint64_t start, uint64_t size, uint64_t address, uint64_t length) {
    return address >= start && length <= size && address - start <= size - length;
}

bool contains(const struct module *m, uint64_t offset, uint64_t length, unsigned flags) {
    for (size_t i = 0; i < m->segments; ++i) {
        const struct segment *s = &m->ph[i];
        if (s->type == PT_LOAD && (!flags || flags == s->flags) &&
            inside(s->address, s->flags == RW ? s->memsz : s->filesz, offset, length)) {
            return true;
        }
    }
    return false;
}

bool in_relro(const struct module *m, uint64_t address, uint64_t size) {
    return inside(m->relro->address, m->relro->memsz, address, size);
}

static bool backed(const struct module *m, const struct segment *s, unsigned flags) {
    for (size_t i = 0; i < m->segments; ++i) {
        const struct segment *load = &m->ph[i];
        if (load->type == PT_LOAD && load->flags == flags &&
            inside(load->address, load->filesz, s->address, s->filesz) &&
            s->offset == load->offset + (s->address - load->address)) {
            return true;
        }
    }
    return false;
}

struct input {
    int fd;
    const uint8_t *bytes;
    uint64_t size;
};

static void fetch(const struct module *m, struct input input, uint64_t offset,
        void *target, size_t length) {
    if (offset > input.size || length > input.size - offset) {
        fail("short image", m->name);
    }
    if (input.bytes) {
        memcpy(target, input.bytes + offset, length);
        return;
    }
    const int fd = input.fd;
    if (lseek(fd, (int64_t)offset, SCENE_SEEK_SET) < 0) {
        fail("seek", m->name);
    }
    uint8_t *p = target;
    while (length) {
        const int64_t got = read(fd, p, length);
        if (got <= 0) {
            fail("short image", m->name);
        }
        p += got;
        length -= (size_t)got;
    }
}

static void assign(const struct module *m, const struct segment **slot, const struct segment *s) {
    if (*slot) {
        fail("duplicate segment", m->name);
    }
    *slot = s;
}

/* LLD may count the page padding only in GNU_RELRO. The file-backed
 * portion must belong to RW and all covered pages must be its own. */
static bool relro_pages(const struct module *m) {
    const struct segment *r = m->relro;
    for (size_t i = 0; i < m->segments; ++i) {
        const struct segment *s = &m->ph[i];
        if (s->type == PT_LOAD && s->flags == RW && end(r) <= end(s) &&
            inside(s->address, s->memsz, r->address, r->filesz) &&
            r->offset == s->offset + (r->address - s->address)) {
            return true;
        }
    }
    return false;
}

static size_t layout(struct module *m, size_t size, bool program) {
    const struct segment *interp = 0;
    size_t bytes = 0;
    for (size_t i = 0; i < m->segments; ++i) {
        const struct segment *s = &m->ph[i];
        if (s->offset > size || s->filesz > size - s->offset || s->filesz > s->memsz ||
            s->address >= SCENE_REGION_MAX || s->memsz > SCENE_REGION_MAX - s->address ||
            s->align > PAGE || (s->align > 1 && ((s->align & (s->align - 1)) ||
            ((s->address ^ s->offset) & (s->align - 1))))) {
            fail("segment bounds", m->name);
        }
        switch (s->type) {
        case 0: case 4: case 6: break; /* NULL, NOTE, PHDR */
        case PT_LOAD:
            if (!s->memsz || down(s->address) < bytes || (!bytes && s->address) ||
                ((s->address ^ s->offset) & (PAGE - 1)) ||
                (s->flags != RO && s->flags != RW && s->flags != RX)) {
                fail("load permissions or alignment", m->name);
            }
            bytes = end(s);
            break;
        case 2: assign(m, &m->dynamic, s); break;
        case 3: assign(m, &interp, s); break;
        case 7: assign(m, &m->tls, s); break;
        case 0x6474e551: /* GNU_STACK */
            if (s->flags != RW) {
                fail("stack permissions", m->name);
            }
            break;
        case 0x6474e552: assign(m, &m->relro, s); break;
        default: fail("unsupported segment", m->name);
        }
    }
    if (!bytes || !m->dynamic || !m->relro || !m->relro->memsz ||
        !relro_pages(m) ||
        !backed(m, m->dynamic, RW) || !in_relro(m, m->dynamic->address, m->dynamic->filesz)) {
        fail("dynamic segment or RELRO", m->name);
    }
    if (program != (interp != 0) || (interp && (!backed(m, interp, RO) ||
        interp->filesz != sizeof(SCENE_INTERPRETER) || !contains(m, m->entry, 1, RX)))) {
        fail("interpreter or entry", m->name);
    }
    if (m->tls && (!m->tls->memsz || m->tls->flags != RO ||
        (m->tls->filesz && !backed(m, m->tls, RW) && !backed(m, m->tls, RO)))) {
        fail("TLS template", m->name);
    }
    return bytes;
}

static void map_input(struct module *m, struct input input, bool program) {
    struct header h;
    fetch(m, input, 0, &h, sizeof(h));
    static const uint8_t magic[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
    if (memcmp(h.ident, magic, sizeof(magic)) || h.type != 3 || h.machine != 62 ||
        h.version != 1 || h.size != sizeof(h) || h.phsize != sizeof(struct segment) ||
        !h.count || h.count > PH_LIMIT || h.phoff < h.size || h.phoff > input.size ||
        h.count > (input.size - h.phoff) / h.phsize) {
        fail("ELF header", m->name);
    }
    m->entry = h.entry;
    m->segments = h.count;
    fetch(m, input, h.phoff, m->ph, h.count * sizeof(struct segment));
    m->base = scene_map(layout(m, input.size, program));
    if (!m->base) {
        fail("memory budget", m->name);
    }
    for (size_t i = 0; i < m->segments; ++i) {
        const struct segment *s = &m->ph[i];
        if (s->type == PT_LOAD && s->filesz) {
            fetch(m, input, s->offset, m->base + s->address, s->filesz);
        }
    }
    for (size_t i = 0; i < m->segments; ++i) {
        const struct segment *s = &m->ph[i];
        if (s->type == 3 && memcmp(m->base + s->address, SCENE_INTERPRETER, s->filesz)) {
            fail("interpreter path", m->name);
        }
    }
}

void map_image(struct module *m, const char *path, bool program) {
    struct scene_stat info;
    if (stat(path, &info) || info.type != SCENE_FILE_REGULAR || info.size > INT64_MAX ||
        !(info.flags & SCENE_FILE_READ_ONLY) || (program && !(info.flags & SCENE_FILE_EXECUTABLE))) {
        fail("unavailable", m->name);
    }
    const int fd = open(path, SCENE_O_STABLE);
    if (fd < 0) {
        fail("open", m->name);
    }
    map_input(m, (struct input){fd, 0, info.size}, program);
    close(fd);
}

void map_bytes(struct module *m, const uint8_t *image, size_t bytes, bool program) {
    map_input(m, (struct input){-1, image, bytes}, program);
}

static void seal(const struct module *m, uint64_t start, uint64_t limit, unsigned mode) {
    if (start < limit &&
        scene_call(SCENE_SYS_LINK, mode, (uintptr_t)m->base + start, limit - start, 0)) {
        fail("page protection", m->name);
    }
}

void protect_image(const struct module *m) {
    uint64_t cursor = 0;
    for (size_t i = 0; i < m->segments; ++i) {
        const struct segment *s = &m->ph[i];
        if (s->type != PT_LOAD) {
            continue;
        }
        seal(m, cursor, down(s->address), SCENE_LINK_READ);
        cursor = end(s);
        if (s->flags != RW) {
            seal(m, down(s->address), cursor, s->flags == RX ? SCENE_LINK_EXEC : SCENE_LINK_READ);
        }
    }
    seal(m, down(m->relro->address), end(m->relro), SCENE_LINK_READ);
}
