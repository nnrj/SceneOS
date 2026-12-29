#include "package.h"

/* Reserve a Variant II area in the static interpreter's PT_TLS. The
 * interpreter never addresses this via local-exec after bootstrap. */
__attribute__((used, aligned(4096))) static _Thread_local uint8_t reserve[STATIC_TLS_SIZE];
struct module modules[MODULE_LIMIT];
size_t module_count;

static const struct module *order[MODULE_LIMIT];
static size_t ordered;

_Noreturn void fail(const char *reason, const char *name) {
    const char *parts[] = {"ld-scene  ", reason, "  ", name, "\n"};
    char message[SCENE_PATH_CAP + 128U];
    size_t used = 0;
    for (size_t i = 0; i < sizeof(parts) / sizeof(*parts); ++i) {
        const size_t n = strlen(parts[i]);
        if (n <= sizeof(message) - used) {
            memcpy(message + used, parts[i], n);
            used += n;
        }
    }
    (void)write_all(2, message, used);
    _Exit(126);
}

struct module *require_library(const char *name) {
    if (!library_identity(name)) {
        fail("library identity", name);
    }
    for (size_t i = 0; i < module_count; ++i) {
        if (!i && !modules[0].library) {
            continue;
        }
        if (!strcmp(modules[i].name, name)) {
            return &modules[i];
        }
    }
    if (module_count == MODULE_LIMIT) {
        fail("too many dependencies", name);
    }
    struct module *m = &modules[module_count++];
    m->name = name;
    return m;
}

static void load(const char *path, const struct package *p, bool trace) {
    modules[0].name = path;
    module_count = 1;
    if (p) {
        modules[0].name = p->name;
        modules[0].library = p->library != 0;
        const struct item *first = &p->items[0];
        map_bytes(modules, (const uint8_t *)p + first->offset, first->size, !p->library);
    } else {
        map_image(modules, path, true);
    }
    uintptr_t top = (uintptr_t)thread_control();
    /* Appending dependencies to this queue preserves breadth-first scope. */
    for (size_t i = 0; i < module_count; ++i) {
        struct module *m = &modules[i];
        if (i) {
            library_load(m, p, trace);
        }
        parse_dynamic(m, !i && !modules[0].library);
        const struct segment *s = m->tls;
        if (s) {
            const uint64_t mask = s->align ? s->align - 1 : 0;
            top -= s->memsz;
            top -= (top - s->address) & mask;
            if ((uintptr_t)thread_control() - top > STATIC_TLS_SIZE) {
                fail("TLS budget", m->name);
            }
            m->block = &thread_control()->modules[i];
            *m->block = (struct tls_block){(uint8_t *)top, s->memsz};
        }
    }
}

static void schedule(struct module *m) {
    if (m->visited) {
        return;
    }
    m->visited = true;
    for (size_t i = 0; i < m->count; ++i) {
        schedule(m->needs[i]);
    }
    order[ordered++] = m;
}

typedef void (*hook)(void);
typedef int (*entry)(int, char **);

void link_image(const char *path, const struct package *p, bool trace) {
    load(path, p, trace);
    for (size_t i = 0; i < module_count; ++i) {
        relocate(&modules[i]);
        check_hooks(&modules[i]);
        protect_image(&modules[i]);
    }
    schedule(modules);
}

int invoke_program(int argc, char **argv) {
    if (scene_call(SCENE_SYS_LINK, SCENE_LINK_FINISH, 0, 0, 0)) {
        fail("cannot drop linker rights", argv[0]);
    }
    for (size_t i = 0; i < ordered; ++i) {
        const struct hooks *h = &order[i]->init;
        if (h->function) {
            ((hook)h->function)();
        }
        for (size_t j = 0; j < h->count; ++j) {
            ((hook)h->array[j])();
        }
    }
    const int result = ((entry)(uintptr_t)(modules[0].base + modules[0].entry))(argc, argv);
    while (ordered) {
        const struct hooks *h = &order[--ordered]->fini;
        for (size_t j = h->count; j; --j) {
            ((hook)h->array[j - 1])();
        }
        if (h->function) {
            ((hook)h->function)();
        }
    }
    return result;
}
