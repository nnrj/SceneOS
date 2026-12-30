/* Static AMD64 kernel link. Follow kernel/linker/x86_64.ld in two
 * passes over the same read-only snapshots. Keep offsets positive until
 * writing the higher-half virtual addresses. No host symbol map, addresses
 * or prelinked contents are inputs. */
char *kernel_inputs[128];
long kernel_bytes[128];
long kernel_count;
long kernel_cursor[8];
long kernel_length[8];
long kernel_start[8];
long kernel_align[8];

void kernel_member(char *data, long size) {
    if (size < 64 || kernel_count >= 128) diagnostic("invalid kernel member");
    kernel_inputs[kernel_count] = data;
    kernel_bytes[kernel_count++] = size;
}

/* Whole-archive order, including unreferenced boot requests. Accept the
 * short System V name form and skip optional index and long-name tables.
 * Member names are metadata and are never used as paths. */
void kernel_archive(void) {
    if (memcmp(object, "!<arch>\n", 8)) {
        kernel_member(object, object_bytes);
        return;
    }
    long at = 8;
    long before = kernel_count;
    while (at < object_bytes) {
        if (!fits(at, 60, object_bytes)) diagnostic("truncated kernel archive");
        char *p = object + at;
        if (p[58] != 96 || p[59] != '\n' || !digit(p[48]) || !memcmp(p, "#1/", 3))
            diagnostic("invalid kernel archive");
        long size = 0;
        long i = 48;
        while (i < 58 && digit(p[i])) size = size * 10 + p[i++] - '0';
        while (i < 58 && p[i] == ' ') ++i;
        at += 60;
        if (i != 58 || !fits(at, size, object_bytes)) diagnostic("invalid archive size");
        if (memcmp(p, "/ ", 2) && memcmp(p, "// ", 3) && memcmp(p, "/SYM64/ ", 8))
            kernel_member(object + at, size);
        at += size;
        if (at & 1) {
            if (at >= object_bytes || object[at] != '\n') diagnostic("invalid archive padding");
            ++at;
        }
    }
    if (before == kernel_count) diagnostic("empty kernel archive");
}

long kernel_family(char *s, char *prefix) {
    long i = 0;
    while (prefix[i] && prefix[i] == s[i]) ++i;
    return !prefix[i] && (!s[i] || s[i] == '.');
}

/* Groups 1..3 share the first read-only load. Keep mergeable strings
 * and constants in source order, as for LLD -O0. */
long kernel_group(struct input_section *s, char *name) {
    long flags = s->flags;
    if (s->type == 8) {
        if (flags == 3 && kernel_family(name, ".bss")) return 7;
        if (!s->size && flags == 0x403 && !strcmp(name, ".tbss")) return 0;
    }
    if (s->type == 1) {
        if (flags == 6 && kernel_family(name, ".text")) return 4;
        if ((flags == 2 || flags == 18 || flags == 50) && kernel_family(name, ".rodata")) {
            if (flags != 2 && (s->stride <= 0 || s->size % s->stride))
                diagnostic("invalid kernel constants");
            return 5;
        }
        if (flags == 3) {
            if (kernel_family(name, ".data")) return 6;
            if (!strcmp(name, ".limine_requests_start")) return 1;
            if (!strcmp(name, ".limine_requests")) return 2;
            if (!strcmp(name, ".limine_requests_end")) return 3;
        }
    }
    diagnostic("unsupported kernel section");
    return 0;
}

void kernel_sections(long emit_image) {
    long strings = read_section_table();
    long table = field(object + 40, 8);
    for (long i = 1; i < section_count; ++i) {
        struct input_section *s = &parts[i];
        char *name = table_name(strings, field(object + table + i * 64, 4));
        if (!(s->flags & 2)) {
            if (s->type == 4) {
                if (s->link != symbol_section || s->info <= 0 || s->info >= section_count ||
                    s->stride != 24 || s->size % 24 || (s->flags & ~64))
                    diagnostic("invalid kernel relocation section");
            } else if (s->type == 9 || s->type == 17) diagnostic("unsupported kernel object");
            continue;
        }
        long k = kernel_group(s, name);
        if (!k) continue;
        s->kind = k;
        s->base = aligned(kernel_cursor[k], s->alignment);
        long limit = k == 7 ? 12582912 : 1228800;
        if (s->size > limit - s->base) diagnostic("kernel section too large");
        kernel_cursor[k] = s->base + s->size;
        if (kernel_align[k] < s->alignment) kernel_align[k] = s->alignment;
        if (emit_image && k != 7) {
            if (kernel_cursor[k] > kernel_length[k]) diagnostic("kernel layout changed");
            memcpy(elf + kernel_start[k] + s->base, object + s->offset, (size_t)s->size);
        }
    }
}

/* File-local symbols stay in the member's symbol table. Only external
 * names enter the shared dictionary. Debug-only references are discarded. */
void kernel_symbols(long resolve_names) {
    char *base = read_symbol_table();
    struct input_section *s = &parts[symbol_section];
    for (long i = 1; i < symbol_count; ++i) {
        char *p = base + 24 * i;
        char *name = table_name(s->link, field(p, 4));
        long index = field(p + 6, 2);
        long type = p[4] & 15;
        long local_binding = i < s->info;
        long value = field(p + 8, 8);
        long size = field(p + 16, 8);
        struct link_symbol *item = &symbols_in[i];
        item->kind = 0;
        if ((p[4] >> 4) != !local_binding || p[5]) diagnostic("unsupported kernel binding");
        if (local_binding && type == 4 && index == 65521 && !value && !size) continue;
        if (index >= section_count || type > 3 || !fits(value, size, parts[index].size))
            diagnostic("invalid kernel symbol");
        long k = parts[index].kind;
        if (local_binding) {
            if (!index) diagnostic("undefined kernel local");
            if (!k) continue;
            item->kind = k;
            item->target = parts[index].base + value;
            item->remaining = parts[index].size - value;
        } else {
            if (type == 3 || (index && (!k || value >= parts[index].size ||
                (type && type != (k == 4 ? 2 : 1))))) diagnostic("invalid kernel export");
            long id = symbol_name(name);
            if (!resolve_names && index) {
                if (defined[id]) diagnostic("duplicate kernel symbol");
                defined[id] = 1;
                global_type[id] = k;
                address[id] = parts[index].base + value;
                symbol_size[id] = parts[index].size - value;
            }
            if (resolve_names) {
                if (!defined[id]) diagnostic("undefined kernel symbol");
                k = global_type[id];
                if (type && type != (k == 4 ? 2 : 1)) diagnostic("kernel symbol type mismatch");
                item->kind = k;
                item->target = address[id];
                item->remaining = symbol_size[id];
            }
        }
    }
}

/* Resolve only static AMD64 address and displacement records. Check
 * signed ranges before narrowing. A PC-relative addend can account
 * for immediate bytes after the displacement as well as the field. */
void kernel_relocate(void) {
    long previous[64];
    memset(previous, 0, sizeof(previous));
    for (long i = 1; i < section_count; ++i) {
        struct input_section *r = &parts[i];
        if (r->type != 4) continue;
        struct input_section *s = &parts[r->info];
        if (!(s->flags & 2)) continue;
        long k = s->kind;
        if (k < 4 || k > 6) diagnostic("invalid kernel relocation destination");
        for (long pos = 0; pos < r->size; pos += 24) {
            char *p = object + r->offset + pos;
            long at = field(p, 8);
            long type = field(p + 8, 4);
            long index = field(p + 12, 4);
            long addend = field(p + 16, 8);
            long width_out = type == 1 ? 8 : 4;
            if (type != 1 && type != 2 && type != 4 && type != 11)
                diagnostic("unsupported kernel relocation");
            if (at < previous[r->info] || !fits(at, width_out, s->size) ||
                !index || index >= symbol_count || !symbols_in[index].kind)
                diagnostic("invalid kernel relocation");
            previous[r->info] = at + width_out;
            struct link_symbol *ref = &symbols_in[index];
            if (type == 4 && (ref->kind != 4 || addend != -4))
                diagnostic("invalid kernel call");
            if (addend < -2147483648 || addend > 2147483647)
                diagnostic("kernel relocation overflow");
            /* PC32 counts from the displacement. A trailing one-, two-
             * or four-byte immediate can shift the effective PC further. */
            long relative = type == 2 || type == 4;
            long offset = relative ? addend + 4 : addend;
            if (offset < (relative ? -4 : 0) || offset >= ref->remaining)
                diagnostic("kernel relocation outside section");
            long dest = kernel_start[k] + s->base + at;
            long value = kernel_start[ref->kind] + ref->target + addend;
            if (relative) value -= dest;
            else value += image_base;
            if (width_out == 4 && (value < -2147483648 || value > 2147483647))
                diagnostic("kernel relocation overflow");
            little(elf + dest, width_out, value);
        }
    }
}

long kernel_layout(void) {
    long entry = symbol_name("kmain");
    if (!defined[entry] || global_type[entry] != 4) diagnostic("missing kernel entry");
    if (kernel_cursor[1] != 32 || !kernel_cursor[2] || kernel_cursor[3] != 16)
        diagnostic("missing Limine request boundaries");
    long next = 4096;
    for (long k = 1; k <= 7; ++k) {
        kernel_length[k] = kernel_cursor[k];
        kernel_cursor[k] = 0;
        if (!kernel_length[k]) diagnostic("missing kernel load section");
        kernel_start[k] = aligned(next, k == 2 || k == 3 ? kernel_align[k] : 4096);
        next = kernel_start[k] + kernel_length[k];
        if (k != 7 && next > 1228800) diagnostic("kernel image too large");
    }
    elf = package_bytes;
    /* The first PT_LOAD is at file offset 4096, VA ffffffff80000000. */
    image_base = -2147487744;
    elf_header(2, image_base + kernel_start[4] + address[entry], 4);
    long requests = kernel_start[3] + kernel_length[3] - kernel_start[1];
    segment(0, 1, 4, kernel_start[1], requests, requests);
    segment(1, 1, 5, kernel_start[4], kernel_length[4], kernel_length[4]);
    segment(2, 1, 4, kernel_start[5], kernel_length[5], kernel_length[5]);
    segment(3, 1, 6, kernel_start[6], kernel_length[6], next - kernel_start[6]);
    memset(elf + kernel_start[4], 0xcc, (size_t)kernel_length[4]);
    return kernel_start[6] + kernel_length[6];
}

/* One path per line. Keep spaces literal and never expand shell syntax
 * or another response file. The list and inputs share one VFS revision. */
long kernel_paths(char **out, long count, char **args) {
    long n = 0;
    for (long i = 0; i < count; ++i) {
        if (args[i][0] != '@') {
            if (n == 128) diagnostic("too many kernel inputs");
            out[n++] = args[i];
            continue;
        }
        long p = raw_end;
        read_source(args[i] + 1);
        long end = raw_end;
        if (p == end) diagnostic("empty kernel list");
        raw[raw_end++] = 0;
        line_no = 1;
        while (p < end) {
            long a = p;
            while (p < end && raw[p] != '\n' && raw[p] != '\r') {
                if ((uint8_t)raw[p] < 32) diagnostic("invalid kernel path");
                ++p;
            }
            if (p == a || p - a >= SCENE_PATH_CAP || raw[a] == '@') diagnostic("invalid kernel path");
            if (n == 128) diagnostic("too many kernel inputs");
            out[n++] = raw + a;
            if (p < end && raw[p] == '\r') {
                raw[p++] = 0;
                if (p == end || raw[p] != '\n') diagnostic("invalid kernel path");
            }
            if (p < end) raw[p++] = 0;
            ++line_no;
        }
    }
    return n;
}

long link_kernel(long argc, char **args, long revision) {
    char *paths[128];
    long sizes[128];
    char *mappings[SCENE_REGION_COUNT];
    long mapped = 0;
    revision_id = revision;
    long count = kernel_paths(paths, argc, args);
    for (long i = 0; i < count; ++i) {
        line_no = i + 1;
        sizes[i] = input_length(paths[i]);
    }
    /* Pack consecutive snapshots together. One mapping per input would
     * exhaust region slots well before reaching 128 small objects. */
    long at = 0;
    while (at < count) {
        long end = at;
        long bytes = 0;
        while (end < count && sizes[end] <= (long)SCENE_REGION_MAX - bytes) bytes += sizes[end++];
        if (!bytes || mapped == SCENE_REGION_COUNT) diagnostic("kernel input limit");
        char *base = scene_map((size_t)bytes);
        if (!base) diagnostic("cannot allocate kernel inputs");
        mappings[mapped++] = base;
        while (at < end) {
            line_no = at + 1;
            object_bytes = sizes[at];
            object = base;
            read_object(paths[at], revision);
            kernel_archive();
            base += object_bytes;
            ++at;
        }
    }
    long length = 0;
    for (long pass = 0; pass < 2; ++pass) {
        for (long i = 0; i < kernel_count; ++i) {
            line_no = i + 1;
            object = kernel_inputs[i];
            object_bytes = kernel_bytes[i];
            kernel_sections(pass);
            kernel_symbols(pass);
            if (pass) kernel_relocate();
        }
        if (!pass) length = kernel_layout();
    }
    /* The Limine start and end markers must surround the request list. */
    if (memcmp(elf + kernel_start[1],
        "\xae\xd1\xe7\x9d\xb3\xf4\xb8\xf6\xcf\xb9\xfc\x40\x69\x1a\xb9\xfa\x16\xe3\xd3\x15\xd0\x6e\x5c\x78\xd9\xb9\x52\x78\x0a\x92\x1e\x18", 32) ||
        memcmp(elf + kernel_start[3], "\x03\x0d\xb1\x1b\x53\xe0\xc0\xad\x62\x4c\x76\x31\x9f\x70\x72\x95", 16))
        diagnostic("invalid Limine request boundaries");
    for (long i = 0; i < mapped; ++i) {
        if (scene_unmap(mappings[i])) diagnostic("kernel input unmap failed");
    }
    return length;
}
