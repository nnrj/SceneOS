/* Source and output descriptors participate in ordinary VFS exclusion.
 * An existing destination is never overwritten. The volume revision is
 * sampled before opening the source, and tracked through publication. */
void save(char *target, long revision, char *data, long bytes) {
    char path[32];
    memcpy(path, "/data/00000000.CCT", 19);
    int fd = -17;
    for (long i = 0; i < 256 && fd == -17; i = i + 1) {
        long v = getpid() * 256 + i;
        for (long k = 13; k >= 6; k = k - 1) {
            path[k] = "0123456789ABCDEF"[v & 15];
            v = v >> 4;
        }
        fd = fs_guarded(revision, 12, path, 1 | 4 | 32 | 64 | 256);
    }
    if (fd < 0) diagnostic("cannot create output or volume changed");
    if (write_all(fd, data, (size_t)bytes) || publish(fd, target)) {
        if (publish(fd, 0)) diagnostic("cannot discard staging file");
        diagnostic("output exists or cannot be published");
    }
}

long version_number(char *name, char *s) {
    if (name[0] < 'a' || name[0] > 'z' || strlen(name) > 31) diagnostic("invalid package name");
    for (long i = 1; name[i]; i = i + 1) {
        long c = name[i];
        if (!(c >= 'a' && c <= 'z') && !digit(c) && c != '_' && c != '-') diagnostic("invalid package name");
    }
    long n = 0;
    if (!*s || *s == '0') diagnostic("positive release required");
    while (*s) {
        if (!digit(*s)) diagnostic("invalid release");
        n = n * 10 + *s - '0';
        if (n > 4294967295) diagnostic("release too large");
        s = s + 1;
    }
    return n;
}

int main(int argc, char **argv) {
    long assembly = argc > 1 && !strcmp(argv[1], "-a");
    long emit_object = argc > 1 && !strcmp(argv[1], "-c");
    freestanding = emit_object && argc >= 5 && (argc & 1) && !strcmp(argv[4], "-ffreestanding");
    long link = argc > 1 && !strcmp(argv[1], "-o");
    long standalone = argc > 1 && !strcmp(argv[1], "-static");
    long kernel = argc > 1 && !strcmp(argv[1], "-kernel");
    if (assembly ? (argc != 4 && (argc != 6 || strcmp(argv[4], "-D"))) :
        emit_object ? (argc != 4 && !freestanding) : link ? argc < 6 : (standalone || kernel) ? argc < 4 : argc != 5) {
        puts("cc SOURCE OUTPUT.spk NAME RELEASE");
        puts("cc -c SOURCE OUTPUT.o [-ffreestanding [-D SYMBOL] ...]");
        puts("cc -a SOURCE OUTPUT.o [-D SYMBOL]");
        puts("cc -o OUTPUT.spk NAME RELEASE INPUT.o ...");
        puts("cc -static OUTPUT.elf INPUT.o ...");
        puts("cc -kernel OUTPUT.elf INPUT.o|INPUT.a|@LIST ...");
        return 2;
    }
    line_no = 1;
    long revision = fs_revision();
    if (revision < 0) diagnostic("data volume unavailable");
    if (emit_object || assembly) {
        if (assembly) assemble(argv[2], argc == 6 ? argv[5] : 0, revision);
        else {
            for (int arg = 5; arg < argc; arg += 2) {
                if (strcmp(argv[arg], "-D")) diagnostic("expected -D");
                char *name = argv[arg + 1];
                if (!letter(*name)) diagnostic("invalid command-line macro");
                for (long i = 1; name[i]; ++i) {
                    if (!letter(name[i]) && !digit(name[i])) diagnostic("invalid command-line macro");
                }
                target_macro(name, "1");
            }
            input(argv[2], revision);
            compile();
        }
        write_object();
        save(argv[3], revision, object, object_bytes);
        puts("Compiled relocatable ELF");
        return 0;
    }
    if (kernel) {
        long length = link_kernel(argc - 3, argv + 3, revision);
        save(argv[2], revision, package_bytes, length);
        puts("Linked SceneOS kernel ELF");
        return 0;
    }
    if (standalone) {
        link_objects(argc - 3, argv + 3, revision);
        long length = native_image(1);
        save(argv[2], revision, package_bytes, length);
        puts("Linked static ELF");
        return 0;
    }
    long version = version_number(argv[3], argv[4]);
    if (link) link_objects(argc - 5, argv + 5, revision);
    else {
        input(argv[1], revision);
        compile();
    }
    long bytes = native_image(0);
    long size = package_image(argv[3], version, bytes);
    save(argv[2], revision, package_bytes, size);
    puts("Compiled native package");
    return 0;
}
