/* AMD64 code generator. Expressions produce RAX. Intermediate values
 * are stacked in evaluation order. Only caller-saved registers are used
 * outside the frame prologue and epilogue. */
char code[1048576];
long pc;
long stacked;
long frame;
long zero_size;
char writable_data[131072];
long writable_size;
long writable_alignment;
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
 * Assembly layout also uses 9 = short branch and 10 = near branch.
 * 11 = initialized writable data offset. */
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
long record_used[256];
long record_align[256];
char flexible[256];
char is_union[256];
char anonymous_union[256];
char memory_result[256];
long bss_alignment;
long field_count;
long field_owner[4096];
long field_name[4096];
long field_offset[4096];
long field_type[4096];
long field_array[4096];

long aggregate(long t) {
    return t >= 16 && t < 256;
}

/* A two-dimensional array has a fixed-size row as its element. Keep
 * the row type distinct from both a scalar and a pointer to a scalar.
 * The normal pointer arithmetic rules can then use its actual stride. */
long row_count;
long row_base[256];
long row_length[256];

long array_row(long t) {
    return t >= 4096 && t < 4352;
}

long width(long t) {
    if (array_row(t)) return width(row_base[t - 4096]) * row_length[t - 4096];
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

long array_length(long incomplete);
long extent_expression(long priority);

long row_type(long element, long count) {
    if (array_row(element)) diagnostic("at most two array dimensions");
    if (aggregate(element) && flexible[element]) diagnostic("array of flexible records");
    if (count > 12582912 / width(element)) diagnostic("array row too large");
    for (long i = 0; i < row_count; ++i) {
        if (row_base[i] == element && row_length[i] == count) return 4096 + i;
    }
    if (row_count >= 256) diagnostic("too many array row types");
    row_base[row_count] = element;
    row_length[row_count] = count;
    return 4096 + row_count++;
}

long trailing_dimension(long t) {
    if (tok != '[') return t;
    long count = array_length(0);
    if (tok == '[') diagnostic("at most two array dimensions");
    return row_type(t, count);
}

long alignment_of(long t) {
    if (array_row(t)) t = row_base[t - 4096];
    if (aggregate(t)) return record_align[t];
    return width(t);
}

long callback(long t) {
    return t >= 3072 && t < 3328;
}

/* Callback types are interned separately from ordinary symbol names. */
#define PARAM_LIMIT 12
long callback_count;
long callback_return[256];
long callback_arity[256];
long callback_param[256 * PARAM_LIMIT];

long callback_type(long ret, long count, long *types) {
    long index = 0;
    while (index < callback_count) {
        if (callback_return[index] == ret && callback_arity[index] == count &&
            !memcmp(callback_param + PARAM_LIMIT * index, types, (size_t)count * sizeof(long))) return 3072 + index;
        index++;
    }
    if (index == 256) diagnostic("too many callback types");
    callback_count++;
    callback_return[index] = ret;
    callback_arity[index] = count;
    memcpy(callback_param + PARAM_LIMIT * index, types, (size_t)count * sizeof(long));
    return 3072 + index;
}
void layout_struct(long t, long packed);
long enum_type(void);

long base_type(void) {
    long t = 0;
    while (keyword("const") || keyword("volatile")) {}
    if (tok == 258 && alias_type[identifier]) {
        t = alias_type[identifier];
        advance();
    } else if (keyword("char") || keyword("int8_t")) t = 1;
    else if (keyword("int") || keyword("int32_t")) t = 2;
    else if (keyword("int64_t")) t = 3;
    else if (keyword("long")) {
        keyword("long");
        keyword("int");
        t = 3;
    }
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
        else if (keyword("long")) {
            keyword("long");
            keyword("int");
            t = 7;
        }
        else {
            keyword("int");
            t = 6;
        }
    } else if (is_word("struct") || is_word("union")) {
        long overlay = is_word("union");
        advance();
        long packed = keyword("__attribute__");
        if (packed) {
            need('(');
            need('(');
            if (!keyword("packed")) diagnostic("unsupported struct attribute");
            need(')');
            need(')');
        }
        long id = tok == '{' ? 0 : name_token();
        t = tag_type[id];
        if (t && (!aggregate(t) || is_union[t] != overlay)) diagnostic("conflicting tag");
        if (!t) {
            if (record_count >= 240) diagnostic("too many struct types");
            t = 16 + record_count++;
            is_union[t] = (char)overlay;
            anonymous_union[t] = (char)(overlay && !id);
            if (id) tag_type[id] = t;
        }
        if (tok == '{') layout_struct(t, packed);
        else if (packed) diagnostic("packed attribute requires definition");
    } else diagnostic("type expected");
    return t;
}

long pointer_declarator(long t) {
    while (take('*')) {
        if (t >= 2048 && !callback(t)) diagnostic("pointer too deep");
        t = t + 256;
        while (keyword("const") || keyword("volatile")) {}
    }
    return t;
}

long parse_type(void) {
    return pointer_declarator(base_type());
}

/* Parentheses bind the pointer before either a fixed row or a function.
 * int (*samples)[2] has the same type as a parameter int samples[][2]. */
long grouped_declarator(long ret, long *name) {
    need('(');
    need('*');
    *name = name_token();
    need(')');
    if (tok == '[') {
        long row = row_type(ret, array_length(0));
        if (tok == '[') diagnostic("at most two array dimensions");
        return row + 256;
    }
    need('(');
    long types[PARAM_LIMIT];
    long count = 0;
    if (!take(')')) {
        while (1) {
            long t = parse_type();
            if (t == 4 && !count && take(')')) break;
            if (count == PARAM_LIMIT) diagnostic("at most twelve parameters");
            if (t == 4) diagnostic("invalid callback parameter");
            if (tok == 258) name_token();
            if (tok == '[') {
                array_length(1);
                t = trailing_dimension(t) + 256;
            }
            if (aggregate(t) && flexible[t]) diagnostic("flexible struct parameter");
            types[count++] = t;
            if (take(')')) break;
            need(',');
        }
    }
    return callback_type(ret, count, types);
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

/* Union members share offset zero. An anonymous union promotes its
 * fields into the enclosing record at the union's aligned offset. */
long layout_depth;
void layout_struct(long t, long packed) {
    layout_depth = layout_depth + 1;
    if (layout_depth > 16) diagnostic("layout nesting limit");
    if (record_align[t]) diagnostic("struct already defined");
    record_align[t] = 1;
    long bytes = 0;
    need('{');
    while (!take('}')) {
        if (flexible[t] && !is_union[t]) diagnostic("flexible array must be last");
        long requested = 0;
        if (keyword("_Alignas")) {
            need('(');
            requested = extent_expression(1);
            need(')');
            if (requested > 16 || (requested & (requested - 1))) diagnostic("invalid member alignment");
        }
        long overlay = is_word("union");
        long shared = base_type();
        if (overlay && take(';')) {
            if (is_union[t] || !anonymous_union[shared] || flexible[shared]) diagnostic("invalid anonymous union");
            long align = packed ? 1 : alignment_of(shared);
            if (requested) {
                if (requested < align) diagnostic("weakened member alignment");
                align = requested;
            }
            if (align > record_align[t]) record_align[t] = align;
            bytes = aligned(bytes, align);
            long end = field_count;
            for (long j = 1; j <= end; ++j) {
                if (field_owner[j] != shared) continue;
                if (field_count >= 4095 || member(t, field_name[j])) diagnostic("duplicate or excessive member");
                long i = ++field_count;
                field_owner[i] = t;
                field_name[i] = field_name[j];
                field_offset[i] = bytes;
                field_type[i] = field_type[j];
                field_array[i] = field_array[j];
            }
            bytes += width(shared);
            continue;
        }
        while (1) {
            long base = pointer_declarator(shared);
            long id = 0;
            if (tok == '(') base = grouped_declarator(base, &id);
            else id = name_token();
            if (field_count >= 4095 || member(t, id)) diagnostic("duplicate or excessive member");
            long i = field_count + 1;
            field_count = i;
            field_owner[i] = t;
            field_name[i] = id;
            field_array[i] = array_length(1);
            base = trailing_dimension(base);
            field_type[i] = base;
            long size = width(base);
            long alignment = alignment_of(base);
            if (aggregate(base) && flexible[base]) {
                if (!is_union[t] || field_array[i]) diagnostic("nested flexible array");
                flexible[t] = 1;
            }
            /* Preserve the inner record's size and field offsets. Only
             * its placement in this record becomes byte-aligned. */
            if (packed) alignment = 1;
            if (requested) {
                if (requested < alignment) diagnostic("weakened member alignment");
                alignment = requested;
            }
            if (field_array[i] < 0) {
                if (is_union[t] || !bytes || tok != ';') diagnostic("invalid flexible array");
                flexible[t] = 1;
                size = 0;
            } else if (field_array[i]) size = size * field_array[i];
            if (size > 12582912) diagnostic("field too large");
            if (alignment > record_align[t]) record_align[t] = alignment;
            if (is_union[t]) {
                field_offset[i] = 0;
                if (size > bytes) bytes = size;
            } else {
                field_offset[i] = aligned(bytes, alignment);
                bytes = field_offset[i] + size;
            }
            if (!take(',')) break;
        }
        need(';');
    }
    if (!bytes || bytes > 12582912) diagnostic("invalid struct size");
    record_bytes[t] = aligned(bytes, record_align[t]);
    /* The supported field types have only INTEGER and MEMORY classes
     * in the AMD64 ABI. Misalignment propagates through nested records. */
    if (record_bytes[t] > 16) memory_result[t] = 1;
    for (long j = 1; j <= field_count; ++j) {
        if (field_owner[j] != t) continue;
        long inner = field_type[j];
        /* Trailing padding, including explicit 16-byte alignment, does
         * not by itself consume a second integer register. */
        long used = field_offset[j];
        if (field_array[j] > 0) used += width(inner) * (field_array[j] - 1);
        if (array_row(inner)) {
            long index = inner - 4096;
            inner = row_base[index];
            used += width(inner) * (row_length[index] - 1);
        }
        used += aggregate(inner) ? record_used[inner] : width(inner);
        if (field_array[j] >= 0 && used > record_used[t]) record_used[t] = used;
        if (field_offset[j] % alignment_of(inner) || (aggregate(inner) && memory_result[inner]))
            memory_result[t] = 1;
    }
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
    if (aggregate(t)) diagnostic("struct value unsupported");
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
char writable_symbol[4096];
char readonly_symbol[4096];
long literal_alignment;
long tls_value[4096];
long array_value[4096];
long address[4096];
long arity[4096];
long signature[4096 * PARAM_LIMIT];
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
enum { LOCAL_STACK, LOCAL_LITERAL, LOCAL_ENUM, LOCAL_STATIC };
char local_storage[1024];
long return_address_slot;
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

long reserve_local(long t, long count) {
    if (count && aggregate(t) && flexible[t]) diagnostic("array of flexible records");
    if (!count) count = 1;
    frame = aligned(frame + width(t) * count, alignment_of(t) > 8 ? 16 : 8);
    if (frame > 32768) diagnostic("function frame too large");
    return frame;
}

void local_symbol(long id, long t, long count, long slot, long storage) {
    if (locals >= 1023 || lookup(id) > scope) diagnostic("duplicate or excessive local");
    locals = locals + 1;
    local_id[locals] = id;
    local_type[locals] = t;
    local_array[locals] = count;
    local_storage[locals] = (char)storage;
    local_slot[locals] = slot;
}

void local(long id, long t, long count) {
    local_symbol(id, t, count, reserve_local(t, count), LOCAL_STACK);
}

long expression(long priority);

void check_pointer(long to, long from) {
    if (to == from || from < 256) return;
    if (callback(to)) diagnostic("incompatible callback");
    if (to >= 256 && to != 260 && from != 260 && (array_row(to - 256) || array_row(from - 256)))
        diagnostic("incompatible array row");
}

void convert_argument(long to, long from) {
    check_pointer(to, from);
    narrow(to);
}

/* System V AMD64 assigns a whole integer aggregate to registers or
 * puts all of it in memory. A later scalar may still use a spare register.
 * Locations 0..5 denote registers. Higher locations index eight-byte
 * stack slots starting at the caller's aligned RSP. */
struct argument_layout {
    long registers;
    long slots;
};

long register_words(long t) {
    if (!aggregate(t)) return 1;
    if (memory_result[t]) return 0;
    return record_used[t] > 8 ? 2 : 1;
}

long place_argument(struct argument_layout *plan, long t) {
    if (aggregate(t) && !record_bytes[t]) diagnostic("incomplete type");
    if (aggregate(t) && flexible[t]) diagnostic("flexible struct parameter");
    long words = register_words(t);
    if (words && plan->registers + words <= 6) {
        plan->registers += words;
        return plan->registers - words;
    }
    if (alignment_of(t) == 16) plan->slots = aligned(plan->slots, 2);
    long start = plan->slots;
    plan->slots += aligned(width(t), 8) / 8;
    if (plan->slots > 4096) diagnostic("argument area too large");
    return 6 + start;
}

void store_argument(long offset) {
    wide(0x89, 0x84); /* mov [rsp+offset], rax */
    emit(0x24);
    displacement(offset);
}

/* Evaluate each argument once, in source order. Keep the register values
 * above the stack arguments until nested calls and record copies finish.
 * Only the object's actual bytes may be read, even at a page boundary. */
long prepare_arguments(long *types, long count, long indirect, long hidden, long slot) {
    struct argument_layout plan = {hidden, 0};
    long locations[PARAM_LIMIT];
    for (long j = 0; j < count; ++j) locations[j] = place_argument(&plan, types[j]);
    long words = plan.slots + plan.registers;
    words += (stacked + words) & 1;
    if (stacked + words > 4096) diagnostic("argument area too large");
    wide(0x81, 0xec); /* sub rsp, words*8 */
    displacement(words * 8);
    stacked += words;
    if (hidden) {
        local_address(slot);
        store_argument(plan.slots * 8);
    }
    for (long j = 0; j < count; ++j) {
        if (tok == ')') diagnostic("missing argument");
        if (j) need(',');
        long t = types[j];
        long place = locations[j];
        long offset = (place < 6 ? plan.slots + place : place - 6) * 8;
        long from = expression(1);
        if (aggregate(t)) {
            if (from != t && from != -t) diagnostic("incompatible struct argument");
            wide(0x89, 0xc6); /* mov rsi, rax */
            wide(0x8d, 0xbc); /* lea rdi, [rsp+offset] */
            emit(0x24);
            displacement(offset);
            emit(0xb9);
            displacement(place < 6 ? record_used[t] : width(t));
            pair(0xf3, 0xa4); /* rep movsb */
        } else {
            convert_argument(t, operand(from));
            store_argument(offset);
        }
    }
    if (tok == ',') diagnostic("extra argument");
    need(')');
    for (long j = 0; j < plan.registers; ++j) {
        emit(j >= 4 ? 0x4c : 0x48);
        pair(0x8b, 0x84 + argreg(j) * 8);
        emit(0x24);
        displacement((plan.slots + j) * 8);
    }
    if (indirect) {
        wide(0x8b, 0x84); /* mov rax, [rsp+words*8] */
        emit(0x24);
        displacement(words * 8);
        ++words;
    }
    stacked -= words;
    return words;
}

long function_call(long id, long indirect) {
    long i = 0;
    long count = arity[id];
    long *types = signature + id * PARAM_LIMIT;
    long t = -global_type[id];
    if (indirect) {
        if (!callback(indirect)) diagnostic("not a callback");
        count = callback_arity[indirect - 3072];
        types = callback_param + (indirect - 3072) * PARAM_LIMIT;
        t = callback_return[indirect - 3072];
        push_value();
    } else if (global_type[id] >= 0 || lookup(id)) diagnostic("undeclared function");
    long slot = 0;
    long hidden = 0;
    if (aggregate(t)) {
        slot = reserve_local(t, 0);
        hidden = memory_result[t];
    }
    long planned = count + hidden > 6;
    for (long j = 0; j < count; ++j) {
        if (aggregate(types[j])) planned = 1;
    }
    long cleanup = 0;
    if (planned) cleanup = prepare_arguments(types, count, indirect, hidden, slot);
    else {
        if (hidden) {
            local_address(slot);
            push_value();
        }
        if (!take(')')) {
            while (1) {
                if (i >= count) diagnostic("extra argument");
                convert_argument(types[i], operand(expression(1)));
                push_value();
                ++i;
                if (take(')')) break;
                need(',');
            }
        }
        if (i != count) diagnostic("missing argument");
        i += hidden;
        while (i) pop_argument(--i);
        if (indirect) {
            emit(0x58); /* pop rax after the arguments */
            --stacked;
        }
        if (stacked & 1) {
            wide(0x83, 0xec);
            emit(8);
            cleanup = 1;
        }
    }
    if (indirect) pair(0xff, 0xd0);
    else {
        emit(0xe8);
        reference(3, id);
    }
    if (cleanup == 1) {
        wide(0x83, 0xc4);
        emit(8);
    } else if (cleanup) {
        wide(0x81, 0xc4);
        displacement(cleanup * 8);
    }
    if (aggregate(t)) {
        if (!hidden) {
            wide(0x89, 0x85); /* mov [rbp-slot], rax */
            displacement(-slot);
            if (register_words(t) == 2) {
                wide(0x89, 0x95); /* mov [rbp-slot+8], rdx */
                displacement(8 - slot);
            }
        }
        local_address(slot);
        return t;
    }
    /* The SysV ABI only guarantees the low byte of a _Bool result. */
    narrow(t == 10 ? 5 : t);
    return t;
}
