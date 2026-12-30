/* AMD64 code generator. Expressions produce RAX. Intermediate values
 * are stacked in evaluation order. Only caller-saved registers are used
 * outside the frame prologue and epilogue. */
char code[1048576];
long pc;
long stacked;
long frame;
long zero_size;
long tls_size;
long fixes;
long fix_pc[32768];
long fix_target[32768];
long fix_kind[32768];

void little(char *p, long n, long value) {
    while (n) {
        *p = (char)value;
        p = p + 1;
        value = value >> 8;
        n = n - 1;
    }
}

void emit(long op) {
    if (pc >= 1048576) diagnostic("code too large");
    code[pc] = (char)op;
    pc = pc + 1;
}

void pair(long a, long b) {
    emit(a);
    emit(b);
}

void wide(long a, long b) {
    emit(0x48);
    pair(a, b);
}

long displacement(long value) {
    if (pc > 1048572) diagnostic("code too large");
    long place = pc;
    little(code + pc, 4, value);
    pc = pc + 4;
    return place;
}

/* Fixups describe PC-relative displacements or local-exec TLS offsets.
 * 1 = literal, 2 = BSS, 3 = named function, 4 = imported GOT slot,
 * 5 = named variable, 6 = local code offset, 7 = named TLS, 8 = TLS offset.
 * Assembly layout also uses 9 = short branch and 10 = near branch. */
void reference(long kind, long target) {
    if (fixes == 32768) diagnostic("too many references");
    fix_kind[fixes] = kind;
    fix_target[fixes] = target;
    fix_pc[fixes] = displacement(0);
    fixes = fixes + 1;
}

void constant(long value) {
    pair(0x48, 0xb8);
    displacement(value);
    displacement(value >> 32);
}

void push_value(void) {
    emit(0x50);
    stacked = stacked + 1;
}

void pop_left(void) {
    pair(0x48, 0x89);
    emit(0xc1); /* mov rcx,rax */
    emit(0x58);
    stacked = stacked - 1;
}

long jump(void) {
    emit(0xe9);
    return displacement(0);
}

long branch(long on_true) {
    wide(0x85, 0xc0);
    pair(0x0f, 0x84 + on_true);
    return displacement(0);
}

void bind(long where, long target) {
    little(code + where, 4, target - where - 4);
}

void compare_result(long condition) {
    pair(0x0f, condition);
    emit(0xc0);
    wide(0x0f, 0xb6);
    emit(0xc0);
}

/* Signed char, int and long have codes 1, 2 and 3. Codes 5, 6 and 7
 * are their unsigned counterparts, 8 and 9 are short, 4 is void, 10 is _Bool.
 * Structs start at 16. Each pointer adds 256. Lvalues have negative types. */
long tag_type[4096];
long enum_value[4096];
char enumerator[4096];
long record_count;
long record_bytes[256];
long record_align[256];
long field_count;
long field_owner[4096];
long field_name[4096];
long field_offset[4096];
long field_type[4096];
long field_array[4096];

long aggregate(long t) {
    return t >= 16 && t < 256;
}

long width(long t) {
    if (t == 4) diagnostic("object of void type");
    if (t == 1 || t == 5 || t == 10) return 1;
    if (t == 2 || t == 6) return 4;
    if (t == 8 || t == 9) return 2;
    if (aggregate(t)) {
        if (!record_bytes[t]) diagnostic("incomplete type");
        return record_bytes[t];
    }
    return 8;
}

long integer_rank(long t) {
    if (t == 1 || t == 5 || t == 8 || t == 9 || t == 10) return 2;
    return t;
}

long common_type(long a, long b) {
    a = integer_rank(a);
    b = integer_rank(b);
    if (a >= 256) return a;
    if (b >= 256) return b;
    if (a == 7 || b == 7) return 7;
    if (a == 3 || b == 3) return 3;
    if (a == 6 || b == 6) return 6;
    return 2;
}

long array_bound(void);
void layout_struct(long t, long packed);
long enum_type(void);

long parse_type(void) {
    long t = 0;
    while (keyword("const") || keyword("volatile")) {}
    if (keyword("char") || keyword("int8_t")) t = 1;
    else if (keyword("int") || keyword("int32_t")) t = 2;
    else if (keyword("long") || keyword("int64_t")) t = 3;
    else if (keyword("void")) t = 4;
    else if (keyword("uint8_t")) t = 5;
    else if (keyword("uint32_t")) t = 6;
    else if (keyword("size_t") || keyword("uint64_t") || keyword("uintptr_t")) t = 7;
    else if (keyword("int16_t") || keyword("short")) t = 8;
    else if (keyword("uint16_t")) t = 9;
    else if (keyword("_Bool")) t = 10;
    else if (keyword("enum")) t = enum_type();
    else if (keyword("unsigned")) {
        if (keyword("char")) t = 5;
        else if (keyword("short")) t = 9;
        else if (keyword("long")) t = 7;
        else {
            keyword("int");
            t = 6;
        }
    } else if (keyword("struct")) {
        long packed = keyword("__attribute__");
        if (packed) {
            need('(');
            need('(');
            if (!keyword("packed")) diagnostic("unsupported struct attribute");
            need(')');
            need(')');
        }
        long id = name_token();
        if (tag_type[id] && !aggregate(tag_type[id])) diagnostic("conflicting tag");
        if (!tag_type[id]) {
            if (record_count >= 240) diagnostic("too many struct types");
            tag_type[id] = 16 + record_count;
            record_count = record_count + 1;
        }
        t = tag_type[id];
        if (tok == '{') layout_struct(t, packed);
        else if (packed) diagnostic("packed attribute requires definition");
    } else diagnostic("type expected");
    while (take('*')) {
        if (t >= 2048) diagnostic("pointer too deep");
        t = t + 256;
        while (keyword("const") || keyword("volatile")) {}
    }
    return t;
}

long aligned(long size, long alignment) {
    return (size + alignment - 1) & -alignment;
}

long member(long t, long id) {
    long i = field_count;
    while (i) {
        if (field_owner[i] == t && field_name[i] == id) return i;
        i = i - 1;
    }
    return 0;
}

/* Anonymous unions share a base address, aligned for the largest member. */
long layout_depth;
void layout_struct(long t, long packed) {
    layout_depth = layout_depth + 1;
    if (layout_depth > 16) diagnostic("layout nesting limit");
    if (record_align[t]) diagnostic("struct already defined");
    record_align[t] = 1;
    long bytes = 0;
    long group = 0;
    long max_size = 0;
    long group_align = 1;
    need('{');
    while (1) {
        if (take('}')) {
            if (!group) break;
            if (!max_size) diagnostic("empty union");
            need(';');
            bytes = aligned(bytes, group_align);
            while (group <= field_count) {
                if (field_owner[group] == t) field_offset[group] = bytes;
                group = group + 1;
            }
            bytes = bytes + aligned(max_size, group_align);
            group = 0;
            continue;
        }
        if (keyword("union")) {
            if (group) diagnostic("nested union");
            need('{');
            group = field_count + 1;
            group_align = 1;
            max_size = 0;
            continue;
        }
        long base = parse_type();
        while (1) {
            long id = name_token();
            if (field_count >= 4095 || member(t, id)) diagnostic("duplicate or excessive member");
            long i = field_count + 1;
            field_count = i;
            field_owner[i] = t;
            field_name[i] = id;
            field_type[i] = base;
            field_array[i] = array_bound();
            long size = width(base);
            long alignment = size;
            if (aggregate(base)) alignment = record_align[base];
            /* Preserve the inner record's size and field offsets. Only
             * its placement in this record becomes byte-aligned. */
            if (packed) alignment = 1;
            if (field_array[i]) size = size * field_array[i];
            if (size > 12582912) diagnostic("field too large");
            if (alignment > record_align[t]) record_align[t] = alignment;
            if (group) {
                if (alignment > group_align) group_align = alignment;
                if (size > max_size) max_size = size;
            } else {
                field_offset[i] = aligned(bytes, alignment);
                bytes = field_offset[i] + size;
            }
            if (!take(',')) break;
        }
        need(';');
    }
    if (!bytes || bytes > 12582912 || group) diagnostic("invalid struct size");
    record_bytes[t] = aligned(bytes, record_align[t]);
    layout_depth = layout_depth - 1;
}

void narrow(long t) {
    if (t == 10) {
        wide(0x85, 0xc0);
        compare_result(0x95);
    }
    if (t == 1) {
        wide(0x0f, 0xbe);
        emit(0xc0);
    }
    if (t == 2) wide(0x63, 0xc0);
    if (t == 6) pair(0x89, 0xc0);
    if (t == 5 || t == 8 || t == 9) {
        if (t == 5) wide(0x0f, 0xb6);
        if (t == 8) wide(0x0f, 0xbf);
        if (t == 9) wide(0x0f, 0xb7);
        emit(0xc0);
    }
    if (aggregate(t)) diagnostic("struct value unsupported");
}

long value(long t) {
    if (t >= 0) return t;
    t = -t;
    if (t == 1) {
        wide(0x0f, 0xbe);
        emit(0);
    } else if (t == 5 || t == 8 || t == 9 || t == 10) {
        if (t == 5 || t == 10) wide(0x0f, 0xb6);
        if (t == 8) wide(0x0f, 0xbf);
        if (t == 9) wide(0x0f, 0xb7);
        emit(0);
    } else if (aggregate(t)) diagnostic("struct load unsupported");
    else if (t == 6) pair(0x8b, 0);
    else if (t == 2) wide(0x63, 0);
    else wide(0x8b, 0);
    return t;
}

long operand(long t) {
    if (t == 4) diagnostic("void value");
    return value(t);
}

void store_at(long t) {
    narrow(t);
    emit(0x59); /* pop rcx */
    stacked = stacked - 1;
    if (t == 1 || t == 5 || t == 10) pair(0x88, 1);
    else if (t == 2 || t == 6) pair(0x89, 1);
    else if (t == 8 || t == 9) {
        emit(0x66);
        pair(0x89, 1);
    }
    else wide(0x89, 1);
}

void local_address(long offset) {
    wide(0x8d, 0x85);
    displacement(-offset);
}

long argreg(long i) {
    if (i == 0) return 7;
    if (i == 1) return 6;
    if (i == 2) return 2;
    if (i == 3) return 1;
    return i - 4;
}

void pop_argument(long i) {
    if (i >= 4) emit(0x41);
    emit(0x58 + argreg(i));
    stacked = stacked - 1;
}

void save_parameter(long i, long offset) {
    if (i >= 4) emit(0x4c);
    else emit(0x48);
    pair(0x89, 0x85 + argreg(i) * 8);
    displacement(-offset);
}

void scale_index(long size) {
    if (size != 1) {
        wide(0x69, 0xc0);
        displacement(size);
    }
}

/* Keep all entries for a function until their lexical scope ends.
 * Global names are indexed by intern ID. */
long global_type[4096];
long tls_value[4096];
long array_value[4096];
long address[4096];
long arity[4096];
long signature[24576];
long imported[4096];
long internal[4096];
long symbol_size[4096];
long imports;
long import_id[64];
long defined[4096];
long local_id[1024];
long local_type[1024];
long local_slot[1024];
long local_array[1024];
long locals;
long scope;
long return_type;
long depth;

long lookup(long id) {
    long i = locals;
    while (i) {
        if (local_id[i] == id) return i;
        i = i - 1;
    }
    return 0;
}

void local(long id, long t, long count) {
    if (locals >= 1023 || lookup(id) > scope) diagnostic("duplicate or excessive local");
    locals = locals + 1;
    local_id[locals] = id;
    local_type[locals] = t;
    local_array[locals] = count;
    if (!count) count = 1;
    frame = (frame + width(t) * count + 7) & -8;
    if (frame > 32768) diagnostic("function frame too large");
    local_slot[locals] = frame;
}

long expression(long priority);

long function_call(long id) {
    long i = 0;
    if (global_type[id] >= 0 || lookup(id)) diagnostic("undeclared function");
    if (!take(')')) {
        while (1) {
            if (i >= arity[id]) diagnostic("extra argument");
            operand(expression(1));
            narrow(signature[id * 6 + i]);
            push_value();
            i = i + 1;
            if (take(')')) break;
            need(',');
        }
    }
    if (i != arity[id]) diagnostic("missing argument");
    while (i) {
        i = i - 1;
        pop_argument(i);
    }
    if (stacked & 1) {
        wide(0x83, 0xec);
        emit(8);
    }
    emit(0xe8);
    reference(3, id);
    if (stacked & 1) {
        wide(0x83, 0xc4);
        emit(8);
    }
    long t = -global_type[id];
    /* The SysV ABI only guarantees the low byte of a _Bool result. */
    narrow(t == 10 ? 5 : t);
    return t;
}
