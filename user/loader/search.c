#include "package.h"

static void report(bool trace, const char *source, const char *name) {
    if (trace) {
        (void)write_all(1, source, strlen(source));
        (void)write_all(1, " ", 1);
        (void)puts(name);
    }
}

void library_load(struct module *m, const struct package *p, bool trace) {
    if (p) {
        const struct item *pin = find_item(p, BIND, m->name);
        const uint32_t source = pin ? pin->source : AUTO;
        for (uint32_t tier = LIB; tier <= STORE_SOURCE; ++tier) {
            if (source && source != tier) {
                continue;
            }
            const struct item *local = find_item(p, tier == LIB ? PRIVATE : STORE_LIB, m->name);
            if (local) {
                report(trace, tier == LIB ? "lib" : "store", m->name);
                map_bytes(m, (const uint8_t *)p + local->offset, local->size, false);
                return;
            }
        }
        if ((source == AUTO || source == USER) && package_name(m->name, true)) {
            struct history h = history(m->name, 0);
            if (h.selected) {
                struct package *other = selected(m->name, h.selected);
                if (!other->library) {
                    fail("expected runtime", m->name);
                }
                report(trace, "user", m->name);
                const struct item *e = &other->items[0];
                map_bytes(m, (const uint8_t *)other + e->offset, e->size, false);
                package_release(other);
                return;
            }
        }
        if (source != AUTO && source != SYSTEM) {
            fail("bound source unavailable", m->name);
        }
    }
    report(trace, "system", m->name);
    char path[sizeof("/share/") + NAME_LIMIT] = "/share/";
    memcpy(path + sizeof("/share/") - 1, m->name, strlen(m->name) + 1);
    map_image(m, path, false);
}
