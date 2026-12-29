#include "../loader/package.h"

static uint32_t release_number(const char *text) {
    uint32_t n = 0;
    if (!text[0] || text[0] == '0') {
        return 0;
    }
    for (; *text; ++text) {
        const uint32_t digit = (uint32_t)(*text - '0');
        if (digit >= 10 || n > (UINT32_MAX - digit) / 10U) {
            return 0;
        }
        n = 10U * n + digit;
    }
    return n;
}

static int64_t snapshot(void) {
    const int64_t revision = fs_revision();
    if (revision < 0) {
        fail("package volume unavailable", STORE);
    }
    return revision;
}

static void unchanged(int64_t revision) {
    if (snapshot() != revision) {
        fail("store changed", STORE);
    }
}

static void install(const char *path, bool commit) {
    struct package *p = package_read(path);
    if (commit) {
        make_store(p->name);
    }
    const int64_t revision = snapshot();
    const struct history h = history(p->name, p->version);
    if (commit && h.requested) {
        fail("release already installed", p->name);
    }
    /* Resolve the entire closure, including TLS, RELRO and hooks, without
     * calling application code. Publish the exact bytes we just checked. */
    link_image(path, p, !commit);
    unchanged(revision);
    if (commit) {
        publish_record(p->name, h.count + 1, p, p->size, revision);
    }
    print_record(p);
}

static void activate(const char *name, uint32_t version) {
    const int64_t revision = snapshot();
    const struct history h = history(name, version);
    const uint32_t target = version ? h.requested : h.previous;
    struct package *p = selected(name, target);
    link_image(name, p, false);
    unchanged(revision);
    if (target != h.selected) {
        struct selection s = {{0}, target, p->version, p->checksum, 0};
        memcpy(s.magic, "SCNSEL01", 8);
        s.checksum = checksum(&s, sizeof(s), &s.checksum);
        publish_record(name, h.count + 1, &s, sizeof(s), revision);
    }
    print_record(p);
}

static int run(int argc, char **argv, bool trace) {
    char *name = argv[0];
    uint32_t version = 0;
    for (char *s = name; *s; ++s) {
        if (*s == '=') {
            version = release_number(s + 1);
            if (!version) {
                fail("invalid release", name);
            }
            *s = 0;
            break;
        }
    }
    const int64_t revision = snapshot();
    const struct history h = history(name, version);
    struct package *p = selected(name, version ? h.requested : h.selected);
    if (p->library && !trace) {
        fail("cannot run a library", name);
    }
    link_image(name, p, trace);
    unchanged(revision);
    if (trace) {
        print_record(p);
        return 0;
    }
    /* No package bytes or store descriptors need to survive the handoff. */
    modules[0].name = name;
    package_release(p);
    return invoke_program(argc, argv);
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "list")) {
        list_store();
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "run")) {
        return run(argc - 2, argv + 2, false);
    }
    if (argc == 3 && !strcmp(argv[1], "versions")) {
        list_versions(argv[2]);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "deps")) {
        return run(1, argv + 2, true);
    }
    if (argc == 3 && (!strcmp(argv[1], "install") || !strcmp(argv[1], "check"))) {
        install(argv[2], !strcmp(argv[1], "install"));
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "rollback")) {
        activate(argv[2], 0);
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "use") && release_number(argv[3])) {
        activate(argv[2], release_number(argv[3]));
        return 0;
    }
    puts("pkg list | versions NAME | check FILE | install FILE");
    puts("pkg deps NAME[=VERSION] | run NAME[=VERSION] [ARGS]");
    puts("pkg use NAME VERSION | rollback NAME");
    return 2;
}
