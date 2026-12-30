/* AMD64 ET_REL writer. Retain real local/global bindings so two C units
 * may use the same static name. The string pool uses a section symbol
 * and a RELA addend, named functions and objects have their own symbols. */
char *object;
long object_bytes;
long object_index[4096];
char asm_ro[4096];

void object_section(long section, long name, long type, long flags, long offset, long size) {
    char *p = object + 64 + section * 64;
    little(p, 4, name);
    little(p + 4, 4, type);
    little(p + 8, 8, flags);
    little(p + 24, 8, offset);
    little(p + 32, 8, size);
    little(p + 48, 8, 1);
}

void table_info(long section, long link, long info) {
    char *p = object + 64 + section * 64;
    little(p + 40, 4, link);
    little(p + 44, 4, info);
    little(p + 48, 8, 8);
    little(p + 56, 8, 24);
}

long mark_targets(long *targets, long size) {
    long entries = 0;
    for (long i = 0; i < size / 8; ++i) {
        if (targets[i]) {
            object_index[targets[i]] = -1;
            ++entries;
        }
    }
    return entries;
}

void write_targets(long section, long name, long owner, long start, long count, long *targets, long size) {
    object_section(section, name, 4, 0, start, count * 24);
    table_info(section, 5, owner);
    for (long i = 0; i < size / 8; ++i) {
        if (!targets[i]) continue;
        char *p = object + start;
        little(p, 8, i * 8);
        little(p + 8, 4, 1); /* R_X86_64_64 */
        little(p + 12, 4, object_index[targets[i]]);
        start += 24;
    }
}

void write_object(void) {
    /* Reserve indices 0 and 1 for STN_UNDEF and the .rodata section. */
    for (long i = 0; i < fixes; ++i) {
        if (fix_kind[i] != 1) object_index[fix_target[i]] = -1;
    }
    long entries = mark_targets(ro_target, literal_size);
    long addresses = mark_targets(data_target, writable_size);
    long symbols = 2;
    long first_global = 0;
    long strings = 1;
    for (long local_group = 1; local_group >= 0; --local_group) {
        if (!local_group) first_global = symbols;
        for (long id = 1; id <= name_count; ++id) {
            if (internal[id] != local_group || (!defined[id] && !object_index[id])) continue;
            if (local_group && !defined[id]) diagnostic("undefined static symbol");
            object_index[id] = symbols++;
            strings += (long)strlen(spelling[id]) + 1;
        }
    }
    long standard_sections = 10 + (entries != 0) + (writable_size != 0) + (addresses != 0);
    long section_count_out = standard_sections + named_count;
    long text_start = 64 + section_count_out * 64;
    long alignment = literal_alignment ? literal_alignment : 1;
    long rodata = aligned(text_start + pc, alignment);
    long data_alignment = writable_alignment > 8 ? writable_alignment : 8;
    long data = aligned(rodata + literal_size, data_alignment);
    long named_start[NAMED_LIMIT + 1];
    long end = data + writable_size;
    for (long i = 1; i <= named_count; ++i) {
        named_start[i] = aligned(end, named_align[i]);
        end = named_start[i] + named_length[i];
    }
    long reloc = aligned(end, 8);
    long pointers = reloc + fixes * 24;
    long data_pointers = pointers + entries * 24;
    long symtab = data_pointers + addresses * 24;
    long strtab = symtab + symbols * 24;
    long sections = strtab + strings;
    object_bytes = sections + (long)sizeof("\0.text\0.rodata\0.bss\0.rela.text\0.symtab\0.strtab\0.shstrtab\0.note.GNU-stack\0.tbss");
    long pointer_name = object_bytes - sections;
    if (writable_size) object_bytes += (long)sizeof(".data");
    long relocation_name = object_bytes - sections;
    if (entries) object_bytes += (long)sizeof(".rela.rodata");
    long address_name = object_bytes - sections;
    if (addresses) object_bytes += (long)sizeof(".rela.data");
    long named_strings = object_bytes - sections;
    for (long i = 1; i <= named_count; ++i) object_bytes += (long)strlen(spelling[named_name[i]]) + 1;
    object = scene_map((size_t)object_bytes);
    if (!object) diagnostic("cannot allocate object");
    object[0] = 127;
    memcpy(object + 1, "ELF\x02\x01\x01", 6);
    little(object + 16, 2, 1);
    little(object + 18, 2, 62);
    little(object + 20, 4, 1);
    little(object + 40, 8, 64);
    little(object + 52, 2, 64);
    little(object + 58, 2, 64);
    little(object + 60, 2, section_count_out);
    little(object + 62, 2, 7);
    object_section(1, 1, 1, 6, text_start, pc);
    little(object + 128 + 48, 8, 16);
    object_section(2, 7, 1, 2, rodata, literal_size);
    little(object + 192 + 48, 8, alignment);
    if (writable_size) {
        object_section(10, pointer_name, 1, 3, data, writable_size);
        little(object + 64 + 10 * 64 + 48, 8, data_alignment);
        memcpy(object + sections + pointer_name, ".data", sizeof(".data"));
        memcpy(object + data, writable_data, (size_t)writable_size);
    }
    if (entries) {
        long section = 10 + (writable_size != 0);
        write_targets(section, relocation_name, 2, pointers, entries, ro_target, literal_size);
        memcpy(object + sections + relocation_name, ".rela.rodata", sizeof(".rela.rodata"));
    }
    if (addresses) {
        write_targets(standard_sections - 1, address_name, 10, data_pointers, addresses, data_target, writable_size);
        memcpy(object + sections + address_name, ".rela.data", sizeof(".rela.data"));
    }
    for (long i = 1; i <= named_count; ++i) {
        long index = standard_sections + i - 1;
        char *name = spelling[named_name[i]];
        long length = (long)strlen(name) + 1;
        object_section(index, named_strings, 1, 3, named_start[i], named_length[i]);
        little(object + 64 + index * 64 + 48, 8, named_align[i]);
        memcpy(object + sections + named_strings, name, (size_t)length);
        named_strings += length;
    }
    object_section(3, 15, 8, 3, reloc, zero_size);
    little(object + 256 + 48, 8, bss_alignment > 8 ? bss_alignment : 8);
    object_section(4, 20, 4, 0, reloc, fixes * 24);
    table_info(4, 5, 1);
    object_section(5, 31, 2, 0, symtab, symbols * 24);
    table_info(5, 6, first_global);
    object_section(6, 39, 3, 0, strtab, strings);
    object_section(7, 47, 3, 0, sections, object_bytes - sections);
    object_section(8, 57, 1, 0, sections, 0);
    object_section(9, 73, 8, 0x403, reloc, tls_size);
    little(object + 640 + 48, 8, 8);
    memcpy(object + sections, "\0.text\0.rodata\0.bss\0.rela.text\0.symtab\0.strtab\0.shstrtab\0.note.GNU-stack\0.tbss", (size_t)pointer_name);
    memcpy(object + text_start, code, (size_t)pc);
    memcpy(object + rodata, literal, (size_t)literal_size);
    object[symtab + 28] = 3;
    little(object + symtab + 30, 2, 2);
    long offset = 1;
    for (long id = 1; id <= name_count; ++id) {
        if (!object_index[id]) continue;
        char *p = object + symtab + object_index[id] * 24;
        long fun = global_type[id] < 0;
        little(p, 4, offset);
        p[4] = (char)((internal[id] ? 0 : 16) + (fun ? 2 : tls_value[id] ? 6 : 1));
        if (defined[id]) {
            long section = asm_ro[id] || readonly_symbol[id] ? 2 : tls_value[id] ? 9 : writable_symbol[id] ? 10 : 3;
            long slot = named_slot[id];
            if (slot) {
                section = standard_sections + slot - 1;
                memcpy(object + named_start[slot] + address[id], writable_data + named_source[id],
                       (size_t)symbol_size[id]);
            }
            little(p + 6, 2, fun ? 1 : section);
            little(p + 8, 8, address[id]);
            little(p + 16, 8, symbol_size[id]);
        }
        long length = (long)strlen(spelling[id]) + 1;
        memcpy(object + strtab + offset, spelling[id], (size_t)length);
        offset += length;
    }
    for (long i = 0; i < fixes; ++i) {
        char *p = object + reloc + i * 24;
        long kind = fix_kind[i];
        long target = fix_target[i];
        little(p, 8, fix_pc[i]);
        little(p + 8, 4, kind == 3 ? 4 : kind == 7 ? 23 : 2);
        little(p + 12, 4, kind == 1 ? 1 : object_index[target]);
        little(p + 16, 8, kind == 1 ? target - 4 : kind == 7 ? 0 : -4);
    }
}

/* Relocatable input is data. Decode little-endian fields only after
 * validating the containing file span. Never follow a file offset as a
 * pointer or execute an input record. */
long field(char *p, long bytes) {
    uint64_t n = 0;
    while (bytes) {
        --bytes;
        n = n * 256 + (unsigned char)p[bytes];
    }
    return (long)n;
}

long fits(long at, long length, long total) {
    return at >= 0 && at <= total && length >= 0 && length <= total - at;
}

long input_length(char *path) {
    struct scene_stat st;
    if (stat(path, &st) || st.type != SCENE_FILE_REGULAR || st.size < 64 || st.size > 2621440)
        diagnostic("invalid object size");
    return (long)st.size;
}

void read_object(char *path, long revision) {
    int fd = fs_guarded(revision, SCENE_SYS_OPEN, path, SCENE_O_STABLE);
    if (fd < 0) diagnostic("cannot open object");
    long used = 0;
    while (used < object_bytes) {
        long n = read(fd, object + used, (size_t)(object_bytes - used));
        if (n <= 0) diagnostic("short object read");
        used += n;
    }
    if (close(fd)) diagnostic("object close failed");
}

struct input_section {
    long type;
    long flags;
    long offset;
    long size;
    long link;
    long info;
    long alignment;
    long stride;
    long kind;
    long base;
};
struct input_section parts[64];
long section_count;
long symbol_section;

char *table_name(long section, long offset) {
    if (section <= 0 || section >= section_count || parts[section].type != 3 ||
        offset < 0 || offset >= parts[section].size) diagnostic("invalid object string");
    char *p = object + parts[section].offset;
    if (p[0] || p[parts[section].size - 1]) diagnostic("unterminated object strings");
    return p + offset;
}

long read_section_table(void) {
    if (object[0] != 127 || memcmp(object + 1, "ELF\x02\x01\x01", 6) ||
        field(object + 16, 2) != 1 || field(object + 18, 2) != 62 || field(object + 20, 4) != 1 ||
        field(object + 24, 8) || field(object + 32, 8) || field(object + 48, 4) ||
        field(object + 52, 2) != 64 || field(object + 56, 2) || field(object + 58, 2) != 64)
        diagnostic("expected x86-64 relocatable ELF");
    long table = field(object + 40, 8);
    section_count = field(object + 60, 2);
    long names_section = field(object + 62, 2);
    if (section_count < 2 || section_count > 64 || table < 64 || (table & 7) ||
        !fits(table, section_count * 64, object_bytes)) diagnostic("invalid section table");
    for (long j = 0; j < 64; ++j) {
        if (object[table + j]) diagnostic("invalid null section");
    }
    symbol_section = 0;
    for (long i = 1; i < section_count; ++i) {
        char *h = object + table + 64 * i;
        struct input_section *s = &parts[i];
        s->type = field(h + 4, 4);
        s->flags = field(h + 8, 8);
        s->offset = field(h + 24, 8);
        s->size = field(h + 32, 8);
        s->link = field(h + 40, 4);
        s->info = field(h + 44, 4);
        s->alignment = field(h + 48, 8);
        s->stride = field(h + 56, 8);
        s->kind = 0;
        s->base = 0;
        if (!s->alignment) s->alignment = 1;
        if (field(h + 16, 8) || s->alignment < 1 || s->alignment > 4096 ||
            (s->alignment & (s->alignment - 1)) || s->size < 0 ||
            !fits(s->offset, s->type == 8 ? 0 : s->size, object_bytes))
            diagnostic("invalid object section");
        if (s->type != 8 && s->size) {
            if (s->offset < 64 || (s->offset < table + section_count * 64 && table < s->offset + s->size))
                diagnostic("object section overlaps header");
            for (long j = 1; j < i; ++j) {
                if (parts[j].type != 8 && parts[j].size && s->offset < parts[j].offset + parts[j].size &&
                    parts[j].offset < s->offset + s->size) diagnostic("overlapping object sections");
            }
        }
        if (s->type == 2) {
            if (symbol_section) diagnostic("multiple symbol tables");
            symbol_section = i;
        }
    }
    if (!symbol_section) diagnostic("missing symbol table");
    return names_section;
}

/* Clang may emit fixed-size constant pools. Keep every entry and its
 * section-relative offset, even when the producer permits merging. */
long constant_section(struct input_section *s, char *name) {
    if (s->flags == 2) return !strcmp(name, ".rodata");
    if (s->flags != 18) return 0;
    long stride = 0;
    if (!strcmp(name, ".rodata.cst4")) stride = 4;
    if (!strcmp(name, ".rodata.cst8")) stride = 8;
    if (!strcmp(name, ".rodata.cst16")) stride = 16;
    if (!strcmp(name, ".rodata.cst32")) stride = 32;
    if (!stride) return 0;
    if (s->stride != stride || s->size % stride) diagnostic("invalid object constants");
    return 1;
}

void read_sections(void) {
    long names_section = read_section_table();
    long table = field(object + 40, 8);
    for (long i = 1; i < section_count; ++i) {
        struct input_section *s = &parts[i];
        char *name = table_name(names_section, field(object + table + 64 * i, 4));
        if (s->type == 1 && s->flags == 6 && !strcmp(name, ".text")) {
            s->kind = 6;
            s->base = aligned(pc, s->alignment);
            if (s->size > 1048576 - s->base) diagnostic("linked code too large");
            memcpy(code + s->base, object + s->offset, (size_t)s->size);
            pc = s->base + s->size;
        } else if (s->type == 1 && constant_section(s, name)) {
            s->kind = 1;
            s->base = aligned(literal_size, s->alignment);
            if (s->size > 131072 - s->base) diagnostic("linked literals too large");
            memcpy(literal + s->base, object + s->offset, (size_t)s->size);
            literal_size = s->base + s->size;
        } else if (s->type == 1 && s->flags == 3 && !strcmp(name, ".data")) {
            s->kind = 11;
            s->base = aligned(writable_size, s->alignment);
            if (s->size > 131072 - s->base) diagnostic("linked data too large");
            memcpy(writable_data + s->base, object + s->offset, (size_t)s->size);
            writable_size = s->base + s->size;
        } else if (s->type == 8 && s->flags == 3 && !strcmp(name, ".bss")) {
            s->kind = 2;
            s->base = aligned(zero_size, s->alignment);
            if (s->size > 12582912 - s->base) diagnostic("linked globals too large");
            zero_size = s->base + s->size;
        } else if (s->type == 8 && s->flags == 0x403 && !strcmp(name, ".tbss")) {
            s->kind = 8;
            s->base = aligned(tls_size, s->alignment);
            if (s->alignment > 8 || s->size > 65536 - s->base) diagnostic("unsupported TLS layout");
            tls_size = aligned(s->base + s->size, 8);
        } else if (s->type == 4 && !(s->flags & ~64)) {
            if (s->link != symbol_section || s->info <= 0 || s->info >= section_count ||
                s->stride != 24 || s->size % 24) diagnostic("invalid object relocations");
        } else if (s->flags || (s->type != 2 && s->type != 3 &&
            !(s->type == 1 && !s->size && !strcmp(name, ".note.GNU-stack"))))
            diagnostic("unsupported object section");
    }
}

/* Resolve local references to section-relative offsets immediately.
 * Leave global IDs pending, since their definitions may come later. */
struct link_symbol {
    long kind;
    long target;
    long remaining;
};
struct link_symbol symbols_in[4098];
long symbol_count;
long symbol_name(char *s) {
    if (!letter(*s)) diagnostic("invalid symbol name");
    long length = 1;
    while (s[length]) {
        if (length >= 131071 || (!letter(s[length]) && !digit(s[length])))
            diagnostic("invalid symbol name");
        ++length;
    }
    return intern(s, length);
}

char *read_symbol_table(void) {
    struct input_section *s = &parts[symbol_section];
    symbol_count = s->size / 24;
    if (s->stride != 24 || s->size % 24 || !symbol_count || symbol_count > 4097 ||
        s->info < 1 || s->info > symbol_count) diagnostic("invalid symbol table");
    char *base = object + s->offset;
    for (long i = 0; i < 24; ++i) {
        if (base[i]) diagnostic("invalid null symbol");
    }
    return base;
}

void read_symbols(void) {
    struct input_section *s = &parts[symbol_section];
    char *base = read_symbol_table();
    for (long i = 1; i < symbol_count; ++i) {
        char *p = base + 24 * i;
        long section = field(p + 6, 2);
        long type = p[4] & 15;
        long value_at = field(p + 8, 8);
        long size = field(p + 16, 8);
        long local_binding = i < s->info;
        char *name = table_name(s->link, field(p, 4));
        struct link_symbol *item = &symbols_in[i];
        item->kind = 0;
        if ((p[4] >> 4) != !local_binding || p[5]) diagnostic("invalid symbol binding");
        if (local_binding && type == 4 && section == 65521 && !value_at && !size) continue;
        if ((type > 3 && type != 6) || section >= section_count || (section && (!parts[section].kind ||
            !fits(value_at, size, parts[section].size)))) diagnostic("invalid object symbol");
        long kind = parts[section].kind;
        long per_thread = type == 6;
        if (section && (per_thread != (kind == 8) || (per_thread && value_at >= parts[section].size)))
            diagnostic("invalid TLS symbol");
        if (local_binding) {
            if (!section) diagnostic("undefined local symbol");
            item->kind = kind;
            item->target = parts[section].base + value_at;
            item->remaining = parts[section].size - value_at;
            continue;
        }
        long id = symbol_name(name);
        long function_symbol = section ? kind == 6 : type == 2;
        if ((type != 0 && type != (function_symbol ? 2 : per_thread ? 6 : 1)) ||
            (section && (kind == 1 || value_at >= parts[section].size)) ||
            (!section && (!type || value_at || size)) ||
            (global_type[id] && ((global_type[id] < 0) != function_symbol || tls_value[id] != per_thread)))
            diagnostic("incompatible object symbol");
        tls_value[id] = per_thread;
        global_type[id] = function_symbol ? -2 : 2;
        if (section) {
            if (defined[id]) diagnostic("duplicate symbol");
            defined[id] = 1;
            writable_symbol[id] = kind == 11;
            address[id] = parts[section].base + value_at;
        }
        item->kind = function_symbol ? 3 : per_thread ? 7 : 5;
        item->target = id;
    }
}

/* Only explicit-addend relocations into the current executable section.
 * This compiler emits each 32-bit field once in increasing order. */
void read_relocations(void) {
    for (long i = 1; i < section_count; ++i) {
        struct input_section *s = &parts[i];
        if (s->type != 4) continue;
        struct input_section *text_part = &parts[s->info];
        if (text_part->kind != 6) diagnostic("invalid relocation section");
        for (long j = 0; j < s->size; j += 24) {
            char *p = object + s->offset + j;
            long place = field(p, 8);
            long type = field(p + 8, 4);
            long sym = field(p + 12, 4);
            long addend = field(p + 16, 8);
            if (!fits(place, 4, text_part->size) || !sym || sym >= symbol_count ||
                fixes >= 32768) diagnostic("invalid relocation range");
            place += text_part->base;
            if (fixes && place < fix_pc[fixes - 1] + 4) diagnostic("overlapping or unordered relocations");
            struct link_symbol *item = &symbols_in[sym];
            long kind = item->kind;
            long target = item->target;
            if (kind == 7 || kind == 8) {
                if (type != 23 || addend) diagnostic("invalid TLS relocation");
            } else if (!kind || (type != 2 && !(type == 4 && (kind == 3 || kind == 6))))
                diagnostic("unsupported object relocation");
            else if (kind == 3 || kind == 5) {
                if (addend != -4) diagnostic("invalid named addend");
            } else {
                if (addend < -4 || addend >= item->remaining - 4) diagnostic("invalid local addend");
                target += addend + 4;
            }
            fix_pc[fixes] = place;
            fix_target[fixes] = target;
            fix_kind[fixes] = kind;
            ++fixes;
        }
    }
}

void link_objects(long count, char **paths, long revision) {
    /* Build the actual import set from the same runtime headers as cc. */
    input(0, revision);
    compile();
    memset(literal, 0, (size_t)literal_size);
    literal_size = 0;
    /* SDK prototypes have been parsed. ELF validation errors refer to the
     * current object. Whole-program resolution has no input line. */
    source_file = 0;
    for (long i = 0; i < count; ++i) {
        link_input = paths[i];
        object_bytes = input_length(paths[i]);
        object = scene_map((size_t)object_bytes);
        if (!object) diagnostic("cannot allocate object");
        read_object(paths[i], revision);
        read_sections();
        read_symbols();
        read_relocations();
        if (scene_unmap(object)) diagnostic("object unmap failed");
    }
    link_input = "link";
}
