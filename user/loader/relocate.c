#include "image.h"

enum x86_64 {
    ABS64 = 1, GLOB_DAT = 6, JUMP_SLOT, RELATIVE, DTPMOD64 = 16, DTPOFF64, TPOFF64
};

struct binding {
    const struct module *owner;
    uint64_t value;
};

static struct binding lookup(const struct module *m, size_t index, bool tls) {
    if (index >= m->symbol_count) {
        fail("symbol index", m->name);
    }
    const struct symbol *ref = &m->symbols[index];
    const char *name = m->strings + ref->name;
    for (size_t i = 0; i < module_count; ++i) {
        const struct module *other = &modules[i];
        for (size_t j = 1; j < other->symbol_count; ++j) {
            const struct symbol *def = &other->symbols[j];
            if (!def->section || strcmp(other->strings + def->name, name)) {
                continue;
            }
            if (((def->info & 15U) == 6) != tls) {
                fail("symbol class", name);
            }
            return (struct binding){other, tls ? def->value : (uintptr_t)other->base + def->value};
        }
    }
    if ((ref->info >> 4) == 2 && !tls) {
        return (struct binding){0};
    }
    fail("undefined symbol", name);
}

static uint64_t resolve(const struct module *m, const struct relocation *r, bool plt) {
    const uint32_t type = (uint32_t)r->info;
    const size_t index = r->info >> 32;
    const uint64_t add = (uint64_t)r->addend;
    if (plt != (type == JUMP_SLOT)) {
        fail("relocation table", m->name);
    }
    switch (type) {
    case RELATIVE:
        if (index) {
            fail("relative symbol", m->name);
        }
        return (uintptr_t)m->base + add;
    case ABS64:
        return (index ? lookup(m, index, false).value : 0) + add;
    case GLOB_DAT:
    case JUMP_SLOT:
        if (!index || add || !in_relro(m, r->target, 8)) {
            fail("unprotected GOT", m->name);
        }
        return lookup(m, index, false).value;
    case DTPMOD64:
    case DTPOFF64:
    case TPOFF64: {
        struct binding b = index ? lookup(m, index, true) : (struct binding){m, 0};
        if (!b.owner->block) {
            fail("absent TLS block", m->name);
        }
        if (type == DTPMOD64) {
            return (size_t)(b.owner - modules) + 1;
        }
        const uint64_t offset = b.value + add;
        if (offset >= b.owner->block->size) {
            fail("TLS offset", m->name);
        }
        return type == DTPOFF64 ? offset :
            (uintptr_t)b.owner->block->base + offset - (uintptr_t)thread_control();
    }
    default: fail("unsupported relocation", m->name);
    }
}

static void apply(struct module *m, const struct table *t, bool plt) {
    for (size_t i = 0; i < t->count; ++i) {
        const struct relocation *r = &t->entries[i];
        if (!contains(m, r->target, 8, RW)) {
            fail("relocation target", m->name);
        }
        const uint64_t value = resolve(m, r, plt);
        memcpy(m->base + r->target, &value, sizeof(value));
    }
}

void relocate(struct module *m) {
    apply(m, &m->data, false);
    apply(m, &m->plt, true);
    if (m->tls && m->tls->filesz) {
        memcpy(m->block->base, m->base + m->tls->address, m->tls->filesz);
    }
}

static bool callable(uintptr_t address) {
    for (size_t i = 0; i < module_count; ++i) {
        const struct module *m = &modules[i];
        if (contains(m, address - (uintptr_t)m->base, 1, RX)) {
            return true;
        }
    }
    return false;
}

void check_hooks(const struct module *m) {
    for (size_t i = 0; i < m->init.count; ++i) {
        if (!callable(m->init.array[i])) {
            fail("initializer", m->name);
        }
    }
    for (size_t i = 0; i < m->fini.count; ++i) {
        if (!callable(m->fini.array[i])) {
            fail("finalizer", m->name);
        }
    }
}
