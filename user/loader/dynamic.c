#include "image.h"

struct tag {
    uint64_t key, value;
};

enum dynamic_tag {
    NEEDED = 1, PLTRELSZ, PLTGOT, HASH, STRTAB, SYMTAB, RELA, RELASZ, RELAENT,
    STRSZ, SYMENT, INIT, FINI, SONAME, PLTREL = 20, DEBUG, JMPREL = 23,
    BIND_NOW, INIT_ARRAY, FINI_ARRAY, INIT_ARRAYSZ, FINI_ARRAYSZ, FLAGS = 30,
    FLAGS_1 = 0x6ffffffb, RELACOUNT = 0x6ffffff9
};

struct dynamic {
    uint64_t tag[FLAGS + 1];
    uint64_t needed[MODULE_LIMIT];
    size_t count;
    uint64_t relative, options;
};

_Static_assert(sizeof(struct symbol) == 24 && sizeof(struct relocation) == 24, "ELF64 tables");

static void tags(struct module *m, struct dynamic *d) {
    const struct segment *s = m->dynamic;
    if (s->address % 8 || s->filesz % sizeof(struct tag) || s->filesz > PAGE) {
        fail("dynamic size", m->name);
    }
    const struct tag *items = (const void *)(m->base + s->address);
    unsigned seen = 0;
    for (size_t i = 0; i < s->filesz / sizeof(*items); ++i) {
        uint64_t k = items[i].key, v = items[i].value;
        if (!k) {
            return;
        }
        if (k == NEEDED && d->count < MODULE_LIMIT) {
            d->needed[d->count++] = v;
            continue;
        }
        if (k == FLAGS_1) {
            d->options = v;
            k = 31;
        } else if (k == RELACOUNT) {
            d->relative = v;
            k = 29;
        } else if ((k >= PLTRELSZ && k <= SONAME) || k == PLTREL || k == DEBUG ||
                   (k >= JMPREL && k <= FINI_ARRAYSZ) || k == FLAGS) {
            d->tag[k] = v;
        } else {
            fail("unsupported dynamic tag", m->name);
        }
        if (seen & (1U << k)) {
            fail("duplicate dynamic tag", m->name);
        }
        seen |= 1U << k;
    }
    fail("unterminated dynamic table", m->name);
}

/* Metadata must stay immutable while relocations write writable segments. */
static const void *metadata(const struct module *m, uint64_t at, size_t bytes, size_t align) {
    if (!at || !bytes || at % align || !contains(m, at, bytes, RO)) {
        fail("metadata bounds", m->name);
    }
    return m->base + at;
}

static const char *string_at(const struct module *m, uint64_t index) {
    for (uint64_t i = index; i < m->string_size && i - index <= 255; ++i) {
        if (!m->strings[i] && i > index) {
            return m->strings + index;
        }
        if (!m->strings[i]) {
            break;
        }
    }
    fail("invalid name", m->name);
}

static void symbols(struct module *m, const uint64_t *t) {
    m->strings = metadata(m, t[STRTAB], t[STRSZ], 1);
    m->string_size = t[STRSZ];
    const uint32_t *hash = metadata(m, t[HASH], 8, 4);
    m->symbol_count = hash[1];
    if (!hash[0] || !hash[1] || hash[1] > 4096 || t[SYMENT] != sizeof(struct symbol) ||
        m->strings[0] || m->strings[m->string_size - 1]) {
        fail("symbol table", m->name);
    }
    metadata(m, t[HASH], (2ULL + hash[0] + hash[1]) * 4, 4);
    m->symbols = metadata(m, t[SYMTAB], m->symbol_count * sizeof(struct symbol), 8);
    for (size_t i = 1; i < m->symbol_count; ++i) {
        const struct symbol *sym = &m->symbols[i];
        const char *name = string_at(m, sym->name);
        const unsigned binding = sym->info >> 4, type = sym->info & 15U;
        if ((binding != 1 && binding != 2) || sym->other || sym->section >= 0xff00 ||
            (type > 2 && type != 6)) {
            fail("symbol kind", name);
        }
        if (sym->section) {
            if (type == 6) {
                if (!m->tls || sym->value >= m->tls->memsz || sym->size > m->tls->memsz - sym->value) {
                    fail("TLS symbol", name);
                }
            } else if (!contains(m, sym->value, sym->size ? sym->size : 1, type == 2 ? RX : 0)) {
                fail("symbol outside image", name);
            }
        }
    }
}

static struct table table(const struct module *m, uint64_t where, size_t size, uint64_t format) {
    if (!size && !where && !format) {
        return (struct table){0};
    }
    if (size % sizeof(struct relocation) || size / sizeof(struct relocation) > 16384 ||
        format != sizeof(struct relocation)) {
        fail("relocation format", m->name);
    }
    return (struct table){metadata(m, where, size, 8), size / sizeof(struct relocation)};
}

static struct hooks hooks(const struct module *m, uint64_t func, uint64_t where, size_t bytes) {
    struct hooks result = {0};
    if (func) {
        if (!contains(m, func, 1, RX)) {
            fail("hook address", m->name);
        }
        result.function = (uintptr_t)m->base + func;
    }
    if (where || bytes) {
        if (!bytes || bytes > PAGE || where % 8 || bytes % 8 || !in_relro(m, where, bytes) ||
            !contains(m, where, bytes, RW)) {
            fail("hook array", m->name);
        }
        result.array = (const void *)(m->base + where);
        result.count = bytes / 8;
    }
    return result;
}

void parse_dynamic(struct module *m) {
    struct dynamic d = {0};
    tags(m, &d);
    const uint64_t *t = d.tag;
    const bool program = m == modules;
    if ((t[FLAGS] & ~UINT64_C(0x18)) || (d.options & ~UINT64_C(0x8000001)) ||
        !!(d.options & 0x8000000) != program) {
        fail("dynamic flags", m->name);
    }
    symbols(m, t);
    if (program ? t[SONAME] != 0 : strcmp(string_at(m, t[SONAME]), m->name) != 0) {
        fail("SONAME mismatch", m->name);
    }
    m->data = table(m, t[RELA], t[RELASZ], t[RELAENT]);
    m->plt = table(m, t[JMPREL], t[PLTRELSZ], t[PLTREL] == RELA ? 24U : 0);
    if (d.relative > m->data.count || (t[PLTGOT] && !in_relro(m, t[PLTGOT], 24))) {
        fail("relocation metadata", m->name);
    }
    m->init = hooks(m, t[INIT], t[INIT_ARRAY], t[INIT_ARRAYSZ]);
    m->fini = hooks(m, t[FINI], t[FINI_ARRAY], t[FINI_ARRAYSZ]);
    for (size_t i = 0; i < d.count; ++i) {
        m->needs[m->count++] = require_library(string_at(m, d.needed[i]));
    }
}
