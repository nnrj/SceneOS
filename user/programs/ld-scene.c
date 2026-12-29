#include "../loader/image.h"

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

static bool identity(const char *s) {
    size_t n = 0;
    while ((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= 'A' && s[n] <= 'Z') ||
           (s[n] >= '0' && s[n] <= '9') || s[n] == '-' || s[n] == '_') {
        ++n;
    }
    if (!n || s[n++] != '@' || s[n] < '1' || s[n] > '9') {
        return false;
    }
    while (s[n] >= '0' && s[n] <= '9') {
        ++n;
    }
    return !s[n] && n < NAME_LIMIT;
}

struct module *require_library(const char *name) {
    if (!identity(name)) {
        fail("library identity", name);
    }
    for (size_t i = 1; i < module_count; ++i) {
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

static void load(const char *path) {
    modules[0].name = path;
    module_count = 1;
    map_image(&modules[0], path, true);
    uintptr_t top = (uintptr_t)thread_control();
    /* Appending dependencies to this queue preserves breadth-first scope. */
    for (size_t i = 0; i < module_count; ++i) {
        struct module *m = &modules[i];
        if (i) {
            char library[sizeof("/share/") + NAME_LIMIT] = "/share/";
            memcpy(library + sizeof("/share/") - 1, m->name, strlen(m->name) + 1);
            map_image(m, library, false);
        }
        parse_dynamic(m);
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

int main(int argc, char **argv) {
    if (!argc) {
        return 126;
    }
    load(argv[0]);
    for (size_t i = 0; i < module_count; ++i) {
        relocate(&modules[i]);
        check_hooks(&modules[i]);
        protect_image(&modules[i]);
    }
    schedule(modules);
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
