/* ELF64 static executable and PIE writer. Packaged PIEs follow a
 * 224-byte SCNPKG01 header. All offsets below are ELF-relative. */
char package_bytes[1228800];
char *elf;
long dynamic_at;
long image_base;

void segment(long index, long kind, long access, long offset, long size, long memory) {
    char *p = elf + 64 + 56 * index;
    little(p, 4, kind);
    little(p + 4, 4, access);
    little(p + 8, 8, offset);
    little(p + 16, 8, image_base + offset);
    little(p + 24, 8, image_base + offset);
    little(p + 32, 8, size);
    little(p + 40, 8, memory);
    if (kind == 1) little(p + 48, 8, 4096);
    else if (kind == 7) little(p + 48, 8, 8);
    else little(p + 48, 8, 1);
}

void tag(long key, long val) {
    little(elf + dynamic_at, 8, key);
    little(elf + dynamic_at + 8, 8, val);
    dynamic_at = dynamic_at + 16;
}

void dynamic_tables(long rw) {
    /* One SysV hash bucket. Symbol 0 is null. All remaining symbols
     * are undefined STB_GLOBAL STT_FUNC imports with eager GLOB_DAT. */
    little(elf + 528, 4, 1);
    little(elf + 532, 4, imports + 1);
    memcpy(elf + 4097, "scene-c@1", 10);
    long used = 11;
    long i = 1;
    while (i <= imports) {
        long id = import_id[i];
        char *s = spelling[id];
        long size = (long)strlen(s) + 1;
        if (used + size > 4096) diagnostic("import names too large");
        memcpy(elf + 4096 + used, s, (size_t)size);
        if (i == 1) little(elf + 536, 4, 1);
        else little(elf + 540 + (i - 1) * 4, 4, i);
        char *symbol = elf + 1024 + i * 24;
        little(symbol, 4, used);
        symbol[4] = 0x12;
        used = used + size;
        char *relocation = elf + 2560 + (i - 1) * 24;
        little(relocation, 8, rw + 256 + i * 8);
        little(relocation + 8, 4, 6);
        little(relocation + 12, 4, i);
        i = i + 1;
    }
    dynamic_at = rw;
    tag(1, 1);
    tag(4, 528);
    tag(5, 4096);
    tag(10, used);
    tag(6, 1024);
    tag(11, 24);
    if (imports) {
        tag(7, 2560);
        tag(8, 24 * imports);
        tag(9, 24);
    }
    tag(0x6ffffffb, 0x8000001);
    tag(0, 0);
}

/* Bind definitions across the full input set before importing from the
 * SDK. Calls to an external runtime function share one RIP-relative
 * jump stub. This also handles PLT32 calls from other object producers. */
long resolve(long standalone) {
    long entry = standalone ? intern("_start", 6) : intern("main", 4);
    if (!defined[entry] || global_type[entry] >= 0 || internal[entry])
        diagnostic(standalone ? "missing _start" : "missing main");
    for (long i = 0; i < fixes; ++i) {
        long id = fix_target[i];
        if (fix_kind[i] == 5 || fix_kind[i] == 7) {
            if (!defined[id] || global_type[id] <= 0 || tls_value[id] != (fix_kind[i] == 7))
                diagnostic("undefined variable or TLS mismatch");
            fix_kind[i] = tls_value[id] ? 8 : writable_symbol[id] ? 11 : readonly_symbol[id] ? 1 : 2;
            fix_target[i] = address[id];
        } else if (fix_kind[i] == 3 && !defined[id]) {
            if (standalone || imported[id] != -1 || internal[id]) diagnostic("undefined function");
            if (imports == 63) diagnostic("too many imports");
            import_id[++imports] = id;
            defined[id] = 1;
            address[id] = pc;
            pair(0xff, 0x25);
            reference(4, imports);
        }
    }
    return address[entry];
}

void elf_header(long type, long entry, long count) {
    elf[0] = 127;
    memcpy(elf + 1, "ELF", 3);
    elf[4] = 2;
    elf[5] = 1;
    elf[6] = 1;
    little(elf + 16, 2, type);
    little(elf + 18, 2, 62);
    little(elf + 20, 4, 1);
    little(elf + 24, 8, entry);
    little(elf + 32, 8, 64);
    little(elf + 52, 2, 64);
    little(elf + 54, 2, 56);
    little(elf + 56, 2, count);
}

long native_image(long standalone) {
    long entry = resolve(standalone);
    image_base = standalone ? 0x400000 : 0;
    long prefix = standalone ? 0 : 224;
    elf = package_bytes + prefix;
    long pool = standalone ? 4096 : 8192;
    long text = (pool + literal_size + 4095) & -4096;
    long rw = (text + pc + 4095) & -4096;
    /* Keep initialized variables out of the loader's RELRO page and
     * preserve the full section alignment of the following BSS. */
    long data = standalone ? rw : rw + 4096;
    long bss = aligned(data + writable_size, 4096);
    if (prefix + bss > 1228800) diagnostic("image too large");
    /* scene-c@1 also needs its errno cell in the loader's 64 KiB area. */
    if (!standalone && tls_size > 65528) diagnostic("insufficient TLS for runtime");
    long count = standalone ? 4 : 7;
    elf_header(standalone ? 2 : 3, image_base + entry + text, count + (tls_size != 0));
    long start = standalone ? 0 : 1;
    segment(start, 1, 4, 0, text, text);
    segment(start + 1, 1, 5, text, pc, pc);
    segment(start + 2, 1, 6, rw, bss - rw, bss - rw + zero_size);
    if (!standalone) {
        memcpy(elf + 512, "/bin/ld-scene", 14);
        dynamic_tables(rw);
        segment(0, 3, 4, 512, 14, 14);
        segment(4, 2, 6, rw, dynamic_at - rw, dynamic_at - rw);
        segment(5, 0x6474e552, 4, rw, 4096, 4096);
    }
    segment(count - 1, 0x6474e551, 6, 0, 0, 0);
    if (tls_size) segment(count, 7, 4, bss, 0, tls_size);
    long i = 0;
    while (i < fixes) {
        long target = fix_target[i];
        if (fix_kind[i] == 8) {
            /* The main program is first below FS:0 in both loaders. */
            if (target < 0 || target >= tls_size) diagnostic("invalid TLS offset");
            little(code + fix_pc[i], 4, target - tls_size);
            ++i;
            continue;
        }
        if (fix_kind[i] == 1) target = target + pool;
        else if (fix_kind[i] == 2) target = target + bss;
        else if (fix_kind[i] == 11) target = target + data;
        else if (fix_kind[i] == 6) target = target + text;
        else if (fix_kind[i] == 3) {
            if (!defined[target]) diagnostic("undefined function");
            target = text + address[target];
        } else target = rw + 256 + 8 * target;
        bind(fix_pc[i], target - text);
        i = i + 1;
    }
    memcpy(elf + pool, literal, (size_t)literal_size);
    memcpy(elf + text, code, (size_t)pc);
    memcpy(elf + data, writable_data, (size_t)writable_size);
    return bss;
}

long crc_tab[256];
long crc32(long bytes) {
    long n = 0;
    while (n < 256) {
        long v = n;
        long j = 0;
        while (j < 8) {
            if (v & 1) v = (v >> 1) ^ 0xedb88320;
            else v = v >> 1;
            j = j + 1;
        }
        crc_tab[n] = v;
        n = n + 1;
    }
    long crc = 0xffffffff;
    for (long i = 0; i < bytes; i = i + 1) {
        crc = (crc >> 8) ^ crc_tab[(crc ^ package_bytes[i]) & 255];
    }
    return crc ^ 0xffffffff;
}

long package_image(char *name, long release, long bytes) {
    long total = bytes + 224;
    memcpy(package_bytes, "SCNPKG01", 8);
    memcpy(package_bytes + 8, name, strlen(name));
    little(package_bytes + 40, 4, release);
    little(package_bytes + 44, 4, 2);
    little(package_bytes + 48, 4, total);
    memcpy(package_bytes + 64, name, strlen(name));
    little(package_bytes + 132, 4, 224);
    little(package_bytes + 136, 4, bytes);
    memcpy(package_bytes + 144, "scene-c@1", 10);
    little(package_bytes + 208, 4, 4);
    little(package_bytes + 212, 4, total);
    little(package_bytes + 220, 4, 4);
    little(package_bytes + 52, 4, crc32(total));
    return total;
}
