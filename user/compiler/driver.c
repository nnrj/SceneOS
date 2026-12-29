/* Source and output descriptors participate in ordinary VFS exclusion.
 * An existing destination is never overwritten. The volume revision is
 * sampled before opening the source, and tracked through publication. */
void input(char *path, long revision) {
    int fd = fs_guarded(revision, 12, path, 128);
    if (fd < 0) diagnostic("cannot open source");
    long size = 0;
    while (1) {
        long n = read(fd, source + size, (size_t)(131073 - size));
        if (n < 0) diagnostic("source read failed");
        if (!n) break;
        size = size + n;
        if (size > 131072) diagnostic("source exceeds 128 KiB");
    }
    if (close(fd)) diagnostic("source close failed");
    for (long i = 0; i < size; i = i + 1) {
        if (!source[i]) diagnostic("zero byte in source");
    }
}

void save(char *target, long revision, long bytes) {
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
    if (write_all(fd, package_bytes, (size_t)bytes) || publish(fd, target)) {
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
    if (argc != 5) {
        puts("cc SOURCE OUTPUT.spk NAME RELEASE");
        return 2;
    }
    line_no = 1;
    long version = version_number(argv[3], argv[4]);
    long revision = fs_revision();
    if (revision < 0) diagnostic("data volume unavailable");
    input(argv[1], revision);
    long start = compile();
    long bytes = native_image(start);
    long size = package_image(argv[3], version, bytes);
    save(argv[2], revision, size);
    puts("Compiled native package");
    return 0;
}
