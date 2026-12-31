/* Local enumerators share the block's ordinary namespace and need no
 * stack space. A local object can hide an outer constant. */
long enum_constant(long id) {
    long i = lookup(id);
    if (i) return local_storage[i] == LOCAL_ENUM ? local_slot[i] : -1;
    return enumerator[id] ? enum_value[id] : -1;
}

/* A deliberately bounded integer subset for array sizes. Reject any
 * intermediate value outside the positive signed-int range (zero is
 * allowed before the final check) instead of wrapping the allocation. */
long extent_expression(long priority) {
    descend();
    long n = 0;
    if (take('(')) {
        n = extent_expression(1);
        need(')');
    } else if (keyword("sizeof")) n = object_size();
    else if (keyword("_Alignof")) n = type_alignment();
    else if (keyword("offsetof")) n = member_offset();
    else if (tok == 258 && enum_constant(identifier) >= 0) {
        n = enum_constant(identifier);
        advance();
    } else {
        if (tok != 256 || number_value < 0 || number_value > 2147483647) diagnostic("invalid array bound");
        n = number_value;
        advance();
    }
    while (precedence(tok) >= priority && precedence(tok) > 1) {
        long op = tok;
        advance();
        long rhs = extent_expression(precedence(op) + 1);
        if (op == '=' * 257) n = n == rhs;
        if (op == '!' + '=' * 256) n = n != rhs;
        if (op == '>') n = n > rhs;
        if (op == '<') n = n < rhs;
        if (op == '>' + '=' * 256) n = n >= rhs;
        if (op == '<' + '=' * 256) n = n <= rhs;
        if (op == '&' * 257) n = n && rhs;
        if (op == '|' * 257) n = n || rhs;
        if (op == '+') n += rhs;
        if (op == '-') n -= rhs;
        if (op == '*') n *= rhs;
        if (op == '&') n &= rhs;
        if (op == '|') n |= rhs;
        if (op == '^') n ^= rhs;
        if ((op == '<' * 257 || op == '>' * 257) && rhs > 31) diagnostic("invalid bound shift");
        if (op == '<' * 257) n <<= rhs;
        if (op == '>' * 257) n >>= rhs;
        if ((op == '/' || op == '%') && !rhs) diagnostic("zero divisor in array bound");
        if (op == '/') n /= rhs;
        if (op == '%') n %= rhs;
        if (n < 0 || n > 2147483647) diagnostic("array bound out of range");
    }
    depth--;
    return n;
}

/* Named enums use unsigned 32-bit storage. An anonymous block enum
 * lives only until the current scope restores the local symbol count. */
long file_enum;
long block_enum;
long enum_type(void) {
    long id = tok == '{' ? 0 : name_token();
    long in_block = block_enum && !id;
    block_enum = 0;
    if (!take('{')) {
        if (tag_type[id] != 6) diagnostic("unknown enum");
        return 6;
    }
    if (tag_type[id] || (!in_block && (!file_enum || depth)) || layout_depth) diagnostic("invalid enum definition");
    if (id) tag_type[id] = 6;
    long n = 0;
    while (1) {
        long item = name_token();
        if (in_block ? lookup(item) > scope : enumerator[item] || global_type[item])
            diagnostic("duplicate enumerator");
        if (take('=')) n = extent_expression(1);
        if (n > 2147483647) diagnostic("enum value out of range");
        if (in_block) local_symbol(item, 2, 0, n++, LOCAL_ENUM);
        else {
            enum_value[item] = n++;
            enumerator[item] = 1;
        }
        if (take('}')) break;
        need(',');
        if (take('}')) break;
    }
    return 6;
}

long array_length(long incomplete) {
    if (!take('[')) return 0;
    if (incomplete && take(']')) return -1;
    long count = extent_expression(1);
    if (count < 1 || count > 8388608) diagnostic("invalid array bound");
    need(']');
    return count;
}

/* Aggregates live in a stable stack slot. An initializer expression can
 * allocate further compound literals, so never infer its base from frame. */
void clear_slot(long offset, long size) {
    local_address(offset);
    wide(0x89, 0xc7);
    emit(0xb9);
    displacement(size);
    pair(0x31, 0xc0);
    pair(0xf3, 0xaa); /* rep stosb */
}

/* Offsets advance from RBP for automatic objects and from the section
 * base for file-backed objects. Share field traversal and bounds checks. */
uint64_t fold_integer(long priority);
void initialize_slot(long t, long count, long offset, char *image);

/* Track absolute addresses by output section and aligned slot. Holes
 * need no relocation, and a later initializer can replace a target.
 * The assembler uses the read-only slots for its dense dq tables. */
long ro_target[16384];
long data_target[16384];

void clear_targets(char *image, long offset, long bytes) {
    long *table = image == literal ? ro_target : data_target;
    for (long i = offset / 8; i * 8 < offset + bytes; ++i) table[i] = 0;
}

void initialize_address(long t, long offset, char *image) {
    long id = 0;
    if (tok == 256 && !number_value) advance();
    else {
        if (!freestanding || !take('&')) diagnostic("expected static object address");
        if (offset % 8) diagnostic("unaligned address initializer");
        id = name_token();
        long local_index = lookup(id);
        if (local_index) {
            if (local_storage[local_index] != LOCAL_STATIC) diagnostic("expected static object address");
            id = local_slot[local_index];
        }
        if (global_type[id] <= 0 || array_value[id] || tls_value[id])
            diagnostic("expected non-TLS object");
        if (t != global_type[id] + 256) diagnostic("incompatible object address");
    }
    little(image + offset, 8, 0);
    clear_targets(image, offset, 8);
    if (!id) return;
    if (image == literal) ro_target[offset / 8] = id;
    else data_target[offset / 8] = id;
}

void initialize_callback(long t, long offset, char *image) {
    if (!freestanding || image != literal) diagnostic("expected freestanding read-only callback");
    if (offset % 8) diagnostic("unaligned callback initializer");
    if (literal_alignment < 8) literal_alignment = 8;
    long id = 0;
    if (tok == 256 && !number_value) advance();
    else {
        take('&');
        id = name_token();
        if (lookup(id) || global_type[id] >= 0) diagnostic("expected declared function");
        if (callback_type(-global_type[id], arity[id], signature + PARAM_LIMIT * id) != t)
            diagnostic("incompatible callback");
    }
    little(image + offset, 8, 0);
    ro_target[offset / 8] = id;
}

void zero_initializer(long offset, long bytes, char *image) {
    if (image) {
        clear_targets(image, offset, bytes);
        memset(image + offset, 0, (size_t)bytes);
    }
    else clear_slot(-offset, bytes);
}

/* A single zero also initializes a nested first member. Keep expressions
 * such as {0 + n, ...} on the ordinary initializer path. */
long zero_list(void) {
    if (tok != 256 || number_value) return 0;
    long start = token_start;
    long literals = literal_size;
    advance();
    take(',');
    if (take('}')) return 1;
    literal_size = literals;
    cursor = start;
    advance();
    return 0;
}

void initialize_record(long t, long offset, char *image) {
    descend();
    need('{');
    zero_initializer(offset, width(t), image);
    if (zero_list()) {
        --depth;
        return;
    }
    long item = 1;
    long nested = 0;
    while (!take('}')) {
        long designated = take('.');
        if (designated) {
            item = member(t, name_token());
            if (!item) diagnostic("unknown initializer member");
        } else {
            if (nested) diagnostic("expected member after nested designator");
            while (item <= field_count && field_owner[item] != t) ++item;
            if (item > field_count) diagnostic("too many struct initializers");
        }
        if (field_array[item] < 0) diagnostic("cannot initialize flexible array");
        long at = field_offset[item];
        long leaf = item;
        long position = offset + at;
        nested = 0;
        while (designated && take('.')) {
            if (field_array[leaf] || !aggregate(field_type[leaf])) diagnostic("expected nested record");
            leaf = member(field_type[leaf], name_token());
            if (!leaf) diagnostic("unknown initializer member");
            if (field_array[leaf] < 0) diagnostic("cannot initialize flexible array");
            position += field_offset[leaf];
            nested = 1;
        }
        if (designated) need('=');
        initialize_slot(field_type[leaf], field_array[leaf], position, image);
        ++item;
        /* An anonymous union contributes one positional initializer. */
        while (item <= field_count && (field_owner[item] != t || field_offset[item] == at)) ++item;
        if (take('}')) break;
        need(',');
    }
    --depth;
}

long array_designator(void) {
    need('[');
    long index = extent_expression(1);
    need(']');
    need('=');
    if (index >= 8388608) diagnostic("array index out of range");
    return index;
}

long byte_string(long t) {
    return tok == 257 && (t == 1 || t == 5);
}

/* Store embedded zeros. Only the terminator may fall outside the array.
 * A standalone read-only string already occupies the tail of the pool. */
long constant_string(long count, long alignment) {
    long length = literal_size - number_value;
    if (length > count + 1) diagnostic("string initializer too long");
    long at = aligned(number_value, alignment);
    if (at > 131072 - count) diagnostic("literal pool full");
    if (at != number_value) {
        memmove(literal + at, literal + number_value, (size_t)(length > count ? count : length));
        memset(literal + number_value, 0, (size_t)(at - number_value));
    }
    if (length < count) memset(literal + at + length, 0, (size_t)(count - length));
    literal_size = at + count;
    return at;
}

void string_slot(long count, long offset, char *image) {
    long size = literal_size - number_value;
    if (size > count + 1) diagnostic("string initializer too long");
    if (size > count) size = count;
    if (image) {
        clear_targets(image, offset, count);
        memcpy(image + offset, literal + number_value, (size_t)size);
        literal_size = number_value;
    } else {
        local_address(-offset);
        wide(0x89, 0xc7);
        wide(0x8d, 0x35); /* lea rsi, [rip + literal] */
        reference(1, number_value);
        emit(0xb9);
        displacement(size);
        pair(0xf3, 0xa4); /* rep movsb */
    }
    if (size < count) zero_initializer(offset + size, count - size, image);
    advance();
}

void initialize_slot(long t, long count, long offset, char *image) {
    if (count && byte_string(t)) string_slot(count, offset, image);
    else if (count) {
        need('{');
        long i = 0;
        long bytes = width(t);
        if ((aggregate(t) || array_row(t)) && zero_list()) {
            zero_initializer(offset, bytes * count, image);
            return;
        }
        /* An index may jump ahead or resume inside an earlier gap.
         * Clear only unvisited ranges so backtracking preserves the tail. */
        long filled = 0;
        while (!take('}')) {
            if (tok == '[') i = array_designator();
            if (i >= count) diagnostic("too many array initializers");
            if (i > filled) zero_initializer(offset + filled * bytes, (i - filled) * bytes, image);
            initialize_slot(t, 0, offset + i * bytes, image);
            ++i;
            if (i > filled) filled = i;
            if (take('}')) break;
            need(',');
        }
        if (filled < count) zero_initializer(offset + filled * bytes, bytes * (count - filled), image);
    } else if (array_row(t)) {
        initialize_slot(row_base[t - 4096], row_length[t - 4096], offset, image);
    } else if (aggregate(t) && tok == '{') initialize_record(t, offset, image);
    else if (image) {
        if (aggregate(t)) diagnostic("expected struct initializer list");
        if (callback(t)) {
            initialize_callback(t, offset, image);
            return;
        }
        if (t >= 256) {
            initialize_address(t, offset, image);
            return;
        }
        uint64_t bits = fold_integer(1);
        if (t == 10) bits = bits != 0;
        clear_targets(image, offset, width(t));
        little(image + offset, width(t), (long)bits);
    } else {
        local_address(-offset);
        push_value();
        assign_value(t, expression(1));
    }
}

/* Determine the length before reserving a slot. Tokenization treats strings
 * and character constants as single tokens, even when they contain commas.
 * Rewind before parsing expressions so their side effects occur once. */
long inferred_count(void) {
    if (tok != '{') diagnostic("expected array initializer list");
    long start = token_start;
    long literals = literal_size;
    long nesting = 0;
    long count = 0;
    long next = 0;
    long element = 0;
    while (1) {
        advance();
        if (!nesting && !element && tok == '[') {
            next = array_designator();
            if (tok == ',' || tok == '}') diagnostic("missing initializer");
        }
        if (!tok) diagnostic("unterminated initializer");
        if (!nesting && (tok == ',' || tok == '}')) {
            if (element && ++next > count) count = next;
            if (count > 8388608) diagnostic("invalid array bound");
            if (tok == '}') break;
            if (!element) diagnostic("missing initializer");
            element = 0;
        } else {
            element = 1;
            if (tok == '(' || tok == '[' || tok == '{') ++nesting;
            if (tok == ')' || tok == ']' || tok == '}') --nesting;
            if (nesting < 0) diagnostic("invalid initializer");
        }
    }
    if (!count) diagnostic("empty inferred array");
    literal_size = literals;
    cursor = start;
    advance();
    return count;
}

/* Read-only local byte arrays occupy a range of the literal section for
 * the whole process lifetime. No stack stores are emitted on entry. */
void constant_bytes(long id, long t, long count) {
    if (t != 5 && t != 1) diagnostic("expected constant byte array");
    if (count > 131072 - literal_size) diagnostic("literal pool full");
    long start = literal_size;
    local_symbol(id, t, count, start, LOCAL_LITERAL);
    while (literal_size < start + count) literal_byte(0);
    need('{');
    long i = 0;
    while (!take('}')) {
        if (tok == '[') i = array_designator();
        if (i >= count) diagnostic("too many array initializers");
        if (tok != 256 || number_value < 0 || number_value > (t == 5 ? 255 : 127))
            diagnostic("expected byte constant");
        literal[start + i++] = (char)number_value;
        advance();
        if (take('}')) break;
        need(',');
    }
}

void static_assertion(void) {
    need('(');
    if (!fold_integer(1)) diagnostic("static assertion failed");
    /* A successful assertion has no run-time string object. */
    long saved_literals = literal_size;
    need(',');
    need(257);
    literal_size = saved_literals;
    need(')');
    need(';');
}

/* A block static keeps its lexical name only in the local scope.
 * Its private ELF symbol uses a spelling unavailable to C identifiers. */
void global_initializer(long id, long t, long readonly, long alignment);

void reserve_zero(long id, long alignment) {
    if (alignment > bss_alignment) bss_alignment = alignment;
    zero_size = aligned(zero_size, alignment);
    address[id] = zero_size;
    zero_size = aligned(zero_size + symbol_size[id], 8);
    if (zero_size > 12582912) diagnostic("global storage too large");
}

long static_count;
void block_object(long name, long t, long count, long init, long readonly) {
    if (count && aggregate(t) && flexible[t]) diagnostic("array of flexible records");
    char key[13] = ".static.0000";
    long serial = ++static_count;
    for (long i = 11; i >= 8; --i) {
        key[i] = (char)('0' + serial % 10);
        serial /= 10;
    }
    long id = intern(key, 12);
    local_symbol(name, t, count, id, LOCAL_STATIC);
    internal[id] = 1;
    defined[id] = 1;
    global_type[id] = t;
    array_value[id] = count;
    symbol_size[id] = width(t) * (count ? count : 1);
    if (init) global_initializer(id, t, readonly, alignment_of(t));
    else reserve_zero(id, alignment_of(t));
}

void declaration(void) {
    if (keyword("_Static_assert")) {
        static_assertion();
        return;
    }
    long persistent = keyword("static");
    long readonly = persistent && is_word("const");
    long is_enum = is_word("enum");
    block_enum = is_enum;
    long shared = base_type();
    block_enum = 0;
    if (is_enum && take(';')) return;
    while (1) {
        long t = pointer_declarator(shared);
        long id = 0;
        if (tok == '(') t = grouped_declarator(t, &id);
        else id = name_token();
        long count = array_length(1);
        t = trailing_dimension(t);
        long init = take('=');
        if (readonly && t == shared && count && init && byte_string(t)) {
            if (count < 0) count = literal_size - number_value;
            local_symbol(id, t, count, constant_string(count, 1), LOCAL_LITERAL);
            advance();
            if (!take(',')) break;
            continue;
        }
        if (count < 0) {
            if (!init) diagnostic("missing array initializer");
            count = byte_string(t) ? literal_size - number_value : inferred_count();
        }
        if (readonly && count && (t == shared || (array_row(t) && row_base[t - 4096] == shared)) &&
            !aggregate(shared) && shared < 256) {
            if (init && (t == 1 || t == 5)) constant_bytes(id, t, count);
            else {
                long start = aligned(literal_size, alignment_of(t));
                if (count > (131072 - start) / width(t)) diagnostic("literal pool full");
                if (literal_alignment < alignment_of(t)) literal_alignment = alignment_of(t);
                while (literal_size < start) literal_byte(0);
                local_symbol(id, t, count, start, LOCAL_LITERAL);
                literal_size += count * width(t);
                if (init) initialize_slot(t, count, start, literal);
                else zero_initializer(start, count * width(t), literal);
            }
        } else if (persistent) {
            block_object(id, t, count, init, readonly && t == shared);
        } else {
            local(id, t, count);
            if (init) initialize_slot(t, count, -frame, 0);
        }
        if (!take(',')) break;
    }
    need(';');
}

long breaks[4096];
long exit_count;
long loop_continue[4096];
long continue_count;
long loops;
long loop_top;

void statement(void);

long local_declaration(void) {
    return type_start() || is_word("static") || is_word("_Static_assert");
}

void block(void) {
    need('{');
    long previous = scope;
    scope = locals;
    while (!take('}')) {
        if (local_declaration()) declaration();
        else statement();
    }
    locals = scope;
    scope = previous;
}

void finish_breaks(long mark) {
    while (exit_count > mark) {
        exit_count = exit_count - 1;
        bind(breaks[exit_count], pc);
    }
}

long switches;
long case_count;
long case_value[2048];
long case_offset[2048];

/* Jump over the body on entry. The dispatch table compares the saved
 * controlling value exactly once per label. Contiguous body code preserves
 * fallthrough and an enclosing loop still owns continue. */
void switch_body(void) {
    need('(');
    long t = integer_rank(operand(expression(1)));
    if (t >= 256) diagnostic("switch requires integer");
    need(')');
    need('{');
    long dispatch = jump();
    long mark = exit_count;
    long start = case_count;
    long fallback = 0;
    long previous = scope;
    scope = locals;
    ++switches;
    while (!take('}')) {
        if (keyword("case")) {
            long negative = take('-');
            long n = extent_expression(1);
            if (negative) n = -n;
            if (t == 6) n = (uint32_t)n;
            need(':');
            if (case_count == 2048) diagnostic("too many cases");
            for (long i = start; i < case_count; ++i) {
                if (case_value[i] == n) diagnostic("duplicate case");
            }
            case_value[case_count] = n;
            case_offset[case_count++] = pc;
        } else if (keyword("default")) {
            if (fallback) diagnostic("duplicate default");
            fallback = pc;
            need(':');
        } else if (local_declaration()) declaration();
        else statement();
    }
    long end = jump();
    bind(dispatch, pc);
    wide(0x89, 0xc2); /* mov rdx, rax */
    for (long i = start; i < case_count; ++i) {
        constant(case_value[i]);
        wide(0x39, 0xc2);
        pair(0x0f, 0x84);
        bind(displacement(0), case_offset[i]);
    }
    if (fallback) bind(jump(), fallback);
    bind(end, pc);
    finish_breaks(mark);
    case_count = start;
    --switches;
    locals = scope;
    scope = previous;
}

void loop_body(long head, long done) {
    long old_top = loop_top;
    long resume = continue_count;
    long mark = exit_count;
    loop_top = head;
    loops = loops + 1;
    statement();
    if (head >= 0) bind(jump(), head);
    if (head < 0) {
        if (!keyword("while")) diagnostic("expected while");
        need('(');
        long condition_at = pc;
        operand(expression(1));
        need(')');
        need(';');
        bind(branch(1), done);
        while (continue_count > resume) {
            continue_count = continue_count - 1;
            bind(loop_continue[continue_count], condition_at);
        }
    } else if (done) bind(done, pc);
    finish_breaks(mark);
    loops = loops - 1;
    loop_top = old_top;
}

/* Copy precisely the object size. A small result might end immediately
 * before an unmapped page. Use a padded slot for register extraction. */
void return_record(void) {
    long t = return_type;
    if (memory_result[t]) {
        local_address(return_address_slot);
        value(-260);
        push_value();
        assign_value(t, expression(1));
    } else {
        long slot = reserve_local(t, 0);
        clear_slot(slot, width(t) > 8 ? 16 : 8);
        local_address(slot);
        push_value();
        assign_value(t, expression(1));
        if (register_words(t) == 2) {
            wide(0x8b, 0x95); /* mov rdx,[rbp-slot+8] */
            displacement(8 - slot);
        }
        wide(0x8b, 0x85); /* mov rax,[rbp-slot] */
        displacement(-slot);
    }
}

/* The freestanding subset models register operands explicitly. Clang's
 * "Nd" permits DX for any port, including a compile-time constant. */
long asm_string(char *text) {
    if (tok != 257 || literal_size - number_value != (long)strlen(text) + 1 ||
        strcmp(text, literal + number_value)) return 0;
    literal_size = number_value;
    advance();
    return 1;
}

/* Save lvalue addresses below the input arguments. Consume them in
 * reverse order after the instruction without changing any result register. */
void asm_lvalue32(void) {
    need('(');
    long t = expression(1);
    if (t != -6 && t != -2) diagnostic("expected 32-bit output");
    need(')');
    push_value();
}

void asm_output32(char *constraint) {
    if (!asm_string(constraint)) diagnostic("expected 32-bit output constraint");
    asm_lvalue32();
}

void asm_store32(long reg) {
    pair(0x41, 0x58); /* pop r8 */
    --stacked;
    pair(0x41, 0x89);
    emit(reg * 8); /* mov [r8], reg32 */
}

void asm_input32(char *constraint) {
    if (!asm_string(constraint)) diagnostic("expected 32-bit input constraint");
    need('(');
    long t = operand(expression(1));
    if (t >= 256 || width(t) > 4) diagnostic("expected 32-bit input");
    need(')');
    push_value();
}

void read_cpu_fields(void) {
    emit(0x53); /* preserve RBX, including across operand evaluation */
    ++stacked;
    need(':');
    long inout = asm_string("+a");
    if (inout) asm_lvalue32();
    else asm_output32("=a");
    need(',');
    asm_output32("=b");
    need(',');
    asm_output32("=c");
    need(',');
    asm_output32("=d");
    if (inout) {
        /* Load the original EAX lvalue through the saved address. */
        wide(0x8b, 0x44);
        pair(0x24, 24);
        pair(0x8b, 0x00);
        pair(0x31, 0xc9); /* use subleaf zero */
    } else {
        need(':');
        asm_input32("a");
        need(',');
        asm_input32("c");
        pair(0x59, 0x58);
        stacked -= 2;
    }
    pair(0x0f, 0xa2);
    asm_store32(2);
    asm_store32(1);
    asm_store32(3);
    asm_store32(0);
    emit(0x5b);
    --stacked;
}

/* MSR index in ECX. RDMSR returns EDX:EAX, and WRMSR consumes the
 * same pair. Resolve all operands before loading the fixed registers. */
void read_model_register(void) {
    need(':');
    asm_output32("=a");
    need(',');
    asm_output32("=d");
    need(':');
    asm_input32("c");
    emit(0x59);
    --stacked;
    pair(0x0f, 0x32);
    asm_store32(2);
    asm_store32(0);
}

void write_model_register(void) {
    need(':');
    need(':');
    asm_input32("c");
    need(',');
    asm_input32("a");
    need(',');
    asm_input32("d");
    need(':');
    if (!asm_string("memory")) diagnostic("expected memory clobber");
    pair(0x5a, 0x58);
    emit(0x59);
    stacked -= 3;
    pair(0x0f, 0x30);
}

void read_cycles(void) {
    need(':');
    asm_output32("=a");
    need(',');
    asm_output32("=d");
    need(':');
    need(':');
    if (!asm_string("memory")) diagnostic("expected memory clobber");
    pair(0x0f, 0xae);
    emit(0xe8); /* lfence */
    pair(0x0f, 0x31);
    pair(0x0f, 0xae);
    emit(0xe8);
    asm_store32(2);
    asm_store32(0);
}

/* The compiler emits memory operations in source order. Use RAX for
 * the 64-bit register operand and require the original memory clobber
 * on control register writes and TLB invalidations. */
void register_output64(void) {
    need(':');
    if (!asm_string("=r")) diagnostic("expected register output");
    need('(');
    long t = expression(1);
    if (t != -7 && t != -3) diagnostic("expected 64-bit output");
    need(')');
    push_value();
}

void read_control(long reg) {
    register_output64();
    pair(0x0f, 0x20);
    emit(0xc0 + reg * 8); /* mov rax, crN */
    store_at(7);
}

void read_flags(long disable) {
    register_output64();
    need(':');
    need(':');
    if (!asm_string("memory")) diagnostic("expected memory clobber");
    pair(0x9c, 0x58); /* pushfq; pop rax */
    if (disable) emit(0xfa);
    store_at(7);
}

void asm_memory_only(void) {
    need(':');
    need(':');
    need(':');
    if (!asm_string("memory")) diagnostic("expected memory clobber");
}

/* Evaluate the two control words and the address of the FXSAVE64 image
 * before touching any control register. All three registers are volatile. */
void restore_initial_fx(void) {
    need(':');
    need(':');
    for (long i = 0; i < 3; ++i) {
        if (i) need(',');
        if (!asm_string("r")) diagnostic("expected register input");
        need('(');
        long t = operand(expression(1));
        if (i == 2) {
            if (t != 257 && t != 261) diagnostic("expected FX byte pointer");
        } else {
            if (t != 7 && t != 3) diagnostic("expected 64-bit input");
            push_value();
        }
        need(')');
    }
    need(':');
    if (!asm_string("memory")) diagnostic("expected memory clobber");
    pair(0x59, 0x5a); /* pop rcx (CR4), pop rdx (CR0), image in rax */
    stacked -= 2;
    pair(0x0f, 0x22);
    emit(0xc2); /* mov cr0, rdx */
    pair(0x0f, 0x22);
    emit(0xe1); /* mov cr4, rcx */
    pair(0xdb, 0xe3); /* fninit */
    wide(0x0f, 0xae);
    emit(0x08); /* fxrstor64 [rax] */
}

void page_control(long invalidate) {
    need(':');
    need(':');
    if (!asm_string("r")) diagnostic("expected register input");
    need('(');
    long t = operand(expression(1));
    if (t != 7 && t != 3 && !(invalidate && t >= 256)) diagnostic("expected 64-bit input");
    need(')');
    need(':');
    if (!asm_string("memory")) diagnostic("expected memory clobber");
    if (invalidate) {
        pair(0x0f, 0x01);
        emit(0x38); /* invlpg [rax] */
    } else {
        pair(0x0f, 0x22);
        emit(0xd8); /* mov cr3, rax */
    }
}

/* IN and OUT always use DX. The operand-size prefix selects AX
 * instead of EAX for the word forms used by ATA and PCI. */
void port_transfer(long input, long bytes) {
    need(':');
    long t = 0;
    if (input) {
        if (!asm_string("=a")) diagnostic("expected accumulator output");
        need('(');
        t = -expression(1);
        if (bytes == 1 && t != 5 && t != 1) diagnostic("expected byte output");
        if (bytes == 2 && t != 8 && t != 9) diagnostic("expected 16-bit output");
        if (bytes == 4 && t != 2 && t != 6) diagnostic("expected 32-bit output");
        need(')');
        push_value();
        need(':');
    } else {
        need(':');
        if (!asm_string("a")) diagnostic("expected accumulator input");
        need('(');
        t = operand(expression(1));
        if (bytes == 1 && t >= 256) diagnostic("expected byte input");
        if (bytes == 2 && t != 8 && t != 9) diagnostic("expected 16-bit input");
        if (bytes == 4 && t != 2 && t != 6) diagnostic("expected 32-bit input");
        need(')');
        push_value();
        need(',');
    }
    if (!asm_string("Nd")) diagnostic("expected port constraint");
    need('(');
    if (operand(expression(1)) >= 256) diagnostic("expected port number");
    need(')');
    if (take(':') && !asm_string("memory")) diagnostic("unsupported asm clobber");
    wide(0x89, 0xc2); /* mov rdx, rax */
    if (!input) {
        emit(0x58);
        --stacked;
    }
    if (bytes == 2) emit(0x66);
    if (input) {
        emit(bytes == 1 ? 0xec : 0xed);
        store_at(t);
    } else emit(bytes == 1 ? 0xee : 0xef);
}

void inline_statement(void) {
    if (!freestanding || !keyword("volatile")) diagnostic("expected freestanding volatile asm");
    need('(');
    if (asm_string("mov %%cr0, %0")) read_control(0);
    else if (asm_string("mov %%cr2, %0")) read_control(2);
    else if (asm_string("mov %%cr3, %0")) read_control(3);
    else if (asm_string("mov %%cr4, %0")) read_control(4);
    else if (asm_string("mov %0, %%cr0; mov %1, %%cr4; fninit; fxrstor64 (%2)")) restore_initial_fx();
    else if (asm_string("mov %0, %%cr3")) page_control(0);
    else if (asm_string("invlpg (%0)")) page_control(1);
    else if (asm_string("cpuid")) read_cpu_fields();
    else if (asm_string("rdmsr")) read_model_register();
    else if (asm_string("wrmsr")) write_model_register();
    else if (asm_string("lfence; rdtsc; lfence")) read_cycles();
    else if (asm_string("pushfq; popq %0")) read_flags(0);
    else if (asm_string("pushfq; popq %0; cli")) read_flags(1);
    else if (asm_string("int3")) emit(0xcc);
    else if (asm_string("cli")) {
        asm_memory_only();
        emit(0xfa);
    } else if (asm_string("sti")) {
        asm_memory_only();
        emit(0xfb);
    } else if (asm_string("sfence")) {
        asm_memory_only();
        pair(0x0f, 0xae);
        emit(0xf8);
    } else if (asm_string("pause")) {
        if (take(':')) {
            need(':');
            need(':');
            if (!asm_string("memory")) diagnostic("unsupported asm clobber");
        }
        pair(0xf3, 0x90);
    } else if (asm_string("inb %1, %0")) port_transfer(1, 1);
    else if (asm_string("inw %1, %0")) port_transfer(1, 2);
    else if (asm_string("inl %1, %0")) port_transfer(1, 4);
    else if (asm_string("outb %0, %1")) port_transfer(0, 1);
    else if (asm_string("outw %0, %1")) port_transfer(0, 2);
    else if (asm_string("outl %0, %1")) port_transfer(0, 4);
    else diagnostic("unsupported inline assembly");
    need(')');
    need(';');
}

/* Labels have function scope, independent of ordinary local variables.
 * Every statement boundary has the same fixed RBP frame and empty
 * temporary stack. No dynamic array bounds or cleanup scopes exist. */
int label_pc[4096];
struct label_reference {
    int name;
    int place;
    int location;
};
struct label_reference transfers[4096];
long transfer_count;

void resolve_labels(void) {
    for (long i = 0; i < transfer_count; ++i) {
        long target = label_pc[transfers[i].name];
        if (!target) {
            long location = transfers[i].location;
            line_no = location & 262143;
            source_file = location >> 18;
            diagnostic("undefined label");
        }
        bind(transfers[i].place, target);
    }
}

void parse_statement(void) {
    if (tok == '{') block();
    else if (tok == 258 && skip_trivia() == ':') {
        long id = name_token();
        if (label_pc[id]) diagnostic("duplicate label");
        label_pc[id] = (int)pc;
        need(':');
        statement();
    } else if (keyword("goto")) {
        if (transfer_count == 4096) diagnostic("too many goto statements");
        struct label_reference *ref = &transfers[transfer_count++];
        ref->location = source_line[token_start];
        ref->name = (int)name_token();
        need(';');
        ref->place = (int)jump();
    } else if (keyword("__asm__")) inline_statement();
    else if (keyword("return")) {
        if (aggregate(return_type)) return_record();
        else if (return_type != 4) {
            operand(expression(1));
            narrow(return_type);
        }
        need(';');
        pair(0xc9, 0xc3);
    } else if (keyword("if")) {
        need('(');
        operand(expression(1));
        need(')');
        long fail = branch(0);
        statement();
        if (keyword("else")) {
            long next = jump();
            bind(fail, pc);
            statement();
            bind(next, pc);
        } else bind(fail, pc);
    } else if (keyword("switch")) {
        switch_body();
    } else if (keyword("do")) {
        loop_body(-1, pc);
    } else if (keyword("while")) {
        need('(');
        long test = pc;
        operand(expression(1));
        need(')');
        loop_body(test, branch(0));
    } else if (keyword("for")) {
        need('(');
        long previous = scope;
        scope = locals;
        if (local_declaration()) declaration();
        else if (!take(';')) {
            value(expression(1));
            need(';');
        }
        long test = pc;
        long limit = 0;
        if (!take(';')) {
            operand(expression(1));
            need(';');
            limit = branch(0);
        }
        long body = jump();
        long step = pc;
        if (!take(')')) {
            do {
                value(expression(1));
            } while (take(','));
            need(')');
        }
        bind(jump(), test);
        bind(body, pc);
        loop_body(step, limit);
        locals = scope;
        scope = previous;
    } else if (keyword("break")) {
        if ((!loops && !switches) || exit_count >= 4096) diagnostic("invalid break");
        breaks[exit_count] = jump();
        exit_count = exit_count + 1;
        need(';');
    } else if (keyword("continue")) {
        if (!loops) diagnostic("continue outside loop");
        if (loop_top < 0) {
            if (continue_count >= 4096) diagnostic("too many continue statements");
            loop_continue[continue_count] = jump();
            continue_count = continue_count + 1;
        } else bind(jump(), loop_top);
        need(';');
    } else if (!take(';')) {
        value(expression(1));
        need(';');
    }
}

void statement(void) {
    descend();
    parse_statement();
    if (stacked) diagnostic("internal stack imbalance");
    depth = depth - 1;
}

void function(long id, long ret, long sdk) {
    if (global_type[id] && global_type[id] != -ret) {
        diagnostic("conflicting function type");
    }
    long hidden = aggregate(ret) && memory_result[ret];
    long i = 0;
    locals = 0;
    scope = 0;
    frame = 0;
    struct argument_layout plan = {hidden, 0};
    long locations[PARAM_LIMIT];
    if (hidden) return_address_slot = reserve_local(260, 0);
    if (!take(')')) {
        while (1) {
            long t = parse_type();
            if (t == 4 && !i && take(')')) break;
            if (i == PARAM_LIMIT) diagnostic("at most twelve parameters");
            long parameter = 0;
            if (tok == '(') t = grouped_declarator(t, &parameter);
            else parameter = name_token();
            if (tok == '[') {
                array_length(1);
                t = trailing_dimension(t) + 256;
            }
            locations[i] = place_argument(&plan, t);
            if (global_type[id] && signature[id * PARAM_LIMIT + i] != t) diagnostic("parameter mismatch");
            signature[id * PARAM_LIMIT + i] = t;
            /* A stack argument is already an independent copy. Its slot
             * has a positive displacement from RBP, unlike a local. */
            if (locations[i] >= 6) local_symbol(parameter, t, 0, -16 - (locations[i] - 6) * 8, 0);
            else local(parameter, t, 0);
            i = i + 1;
            if (take(')')) break;
            need(',');
        }
    }
    if (global_type[id] && arity[id] != i) diagnostic("parameter count mismatch");
    global_type[id] = -ret;
    arity[id] = i;
    if (take(';')) {
        if (sdk) imported[id] = -1;
        return;
    }
    if (aggregate(ret) && !record_bytes[ret]) diagnostic("incomplete result type");
    if (defined[id]) diagnostic("function defined twice");
    defined[id] = 1;
    address[id] = pc;
    return_type = ret;
    emit(0x55);
    wide(0x89, 0xe5);
    wide(0x81, 0xec);
    long prologue = displacement(0);
    if (hidden) save_parameter(0, return_address_slot);
    i = 0;
    while (i < locals) {
        if (locations[i] < 6) {
            save_parameter(locations[i], local_slot[i + 1]);
            if (register_words(local_type[i + 1]) == 2)
                save_parameter(locations[i] + 1, local_slot[i + 1] - 8);
        }
        i = i + 1;
    }
    memset(label_pc, 0, sizeof(label_pc));
    transfer_count = 0;
    need('{');
    while (!take('}')) {
        if (local_declaration()) declaration();
        else statement();
    }
    resolve_labels();
    pair(0x31, 0xc0);
    pair(0xc9, 0xc3);
    little(code + prologue, 4, (frame + 15) & -16);
    symbol_size[id] = pc - address[id];
}

/* Static assertions and integer initializers use the target's arithmetic
 * conversions. Array extents retain the separate non-wrapping evaluator. */
uint64_t constant_bits(uint64_t n, long t) {
    if (t == 1) return (uint64_t)(int8_t)n;
    if (t == 5) return (uint8_t)n;
    if (t == 8) return (uint64_t)(int16_t)n;
    if (t == 9) return (uint16_t)n;
    if (t == 10) return n != 0;
    if (t == 2) return (uint64_t)(int32_t)n;
    if (t == 6) return (uint32_t)n;
    return n;
}

long folded_type;
uint64_t fold_integer(long priority) {
    descend();
    uint64_t n = 0;
    long t = 2;
    if (take('(')) {
        if (type_start()) {
            t = parse_type();
            need(')');
            if (t == 4 || t > 10) diagnostic("expected integer cast");
            /* Narrow at the cast, then promote for the enclosing operator.
             * Nested casts must see the signed or unsigned result first. */
            n = constant_bits(fold_integer(12), t);
            t = integer_rank(t);
        } else {
            n = fold_integer(1);
            t = folded_type;
            need(')');
        }
    } else if (tok == '+' || tok == '-' || tok == '!' || tok == '~') {
        long op = tok;
        advance();
        n = fold_integer(12);
        t = folded_type;
        if (op == '-') {
            if ((t == 2 && n == UINT64_C(0xffffffff80000000)) ||
                (t == 3 && n == UINT64_C(0x8000000000000000))) diagnostic("constant overflow");
            n = 0U - n;
        }
        if (op == '~') n = ~n;
        if (op == '!') {
            n = !n;
            t = 2;
        }
        n = constant_bits(n, t);
    } else if (keyword("sizeof")) {
        n = (uint64_t)object_size();
        t = 7;
    } else if (keyword("offsetof")) {
        n = (uint64_t)member_offset();
        t = 7;
    } else if (keyword("_Alignof")) {
        n = (uint64_t)type_alignment();
        t = 7;
    } else if (tok == 258 && enum_constant(identifier) >= 0) {
        n = (uint64_t)enum_constant(identifier);
        advance();
    } else {
        if (tok != 256) diagnostic("expected integer initializer");
        n = (uint64_t)number_value;
        t = integer_type;
        advance();
    }
    while (precedence(tok) >= priority && precedence(tok) > 1) {
        long op = tok;
        long rank = precedence(op);
        advance();
        uint64_t b = fold_integer(rank + 1);
        if (rank == 2 || rank == 3) {
            n = rank == 2 ? (n || b) : (n && b);
            t = 2;
            continue;
        }
        if (rank != 9) {
            t = common_type(t, folded_type);
            b = constant_bits(b, t);
        }
        uint64_t a = constant_bits(n, t);
        long uns = t == 6 || t == 7;
        long bits = width(t) * 8;
        uint64_t sign = UINT64_C(1) << (bits - 1);
        if (rank == 7 || rank == 8) {
            long less = uns ? a < b : (int64_t)a < (int64_t)b;
            if (op == '<') n = (uint64_t)less;
            if (op == '>') n = !less && a != b;
            if (op == '<' + '=' * 256) n = less || a == b;
            if (op == '>' + '=' * 256) n = !less;
            if (op == '=' * 257) n = a == b;
            if (op == '!' + '=' * 256) n = a != b;
            t = 2;
            continue;
        }
        if (op == '+') {
            n = a + b;
            if (!uns && ((n ^ a) & (n ^ b) & sign)) diagnostic("constant overflow");
        } else if (op == '-') {
            n = a - b;
            if (!uns && ((a ^ b) & (n ^ a) & sign)) diagnostic("constant overflow");
        } else if (op == '*') {
            if (!uns) {
                uint64_t x = a & sign ? 0U - a : a;
                uint64_t y = b & sign ? 0U - b : b;
                uint64_t limit = (a ^ b) & sign ? sign : sign - 1U;
                if (y && x > limit / y) diagnostic("constant overflow");
            }
            n = a * b;
        } else if (op == '/' || op == '%') {
            if (!b) diagnostic("zero divisor in constant");
            if (!uns && a == constant_bits(sign, t) && b == UINT64_MAX) diagnostic("constant overflow");
            if (uns) n = op == '/' ? a / b : a % b;
            else if (op == '/') n = (uint64_t)((int64_t)a / (int64_t)b);
            else n = (uint64_t)((int64_t)a % (int64_t)b);
        } else if (rank == 9) {
            if (b >= (uint64_t)bits) diagnostic("invalid constant shift");
            if (op == '<' * 257) {
                if (!uns && a > ((sign - 1U) >> b)) diagnostic("constant overflow");
                n = a << b;
            } else n = uns ? a >> b : (uint64_t)((int64_t)a >> b);
        } else if (op == '&') n = a & b;
        else if (op == '|') n = a | b;
        else if (op == '^') n = a ^ b;
        else diagnostic("invalid constant operator");
        n = constant_bits(n, t);
    }
    folded_type = t;
    --depth;
    return n;
}

/* Keep explicitly placed objects in the unused tail of writable_data.
 * The writer gathers them by section, even for interleaved declarations.
 * Slot zero denotes an ordinary object. */
#define NAMED_LIMIT 16
long named_count;
long named_bytes;
long named_name[NAMED_LIMIT + 1];
long named_length[NAMED_LIMIT + 1];
long named_align[NAMED_LIMIT + 1];
char named_slot[4096];
long named_source[4096];

long section_attribute(void) {
    if (!freestanding) diagnostic("section requires freestanding C");
    need('(');
    need('(');
    long used = 0;
    long name = 0;
    while (1) {
        if (!used && keyword("used")) used = 1;
        else if (!name && keyword("section")) {
            need('(');
            if (tok != 257) diagnostic("expected section name");
            char *s = literal + number_value;
            long n = literal_size - number_value - 1;
            if (n < 2 || n > 63 || *s != '.') diagnostic("invalid section name");
            for (long i = 1; i < n; ++i) {
                if (!letter(s[i]) && !digit(s[i]) && s[i] != '.') diagnostic("invalid section name");
            }
            if (n <= 6 || (memcmp(s, ".data.", 6) && strcmp(s, ".limine_requests_start") &&
                    strcmp(s, ".limine_requests") && strcmp(s, ".limine_requests_end")))
                diagnostic("unsupported writable section");
            name = intern(s, n);
            literal_size = number_value;
            advance();
            need(')');
        } else diagnostic("unsupported or duplicate attribute");
        if (!take(',')) break;
    }
    need(')');
    need(')');
    if (!name) diagnostic("expected section attribute");
    for (long i = 1; i <= named_count; ++i) {
        if (named_name[i] == name) return i;
    }
    if (named_count == NAMED_LIMIT) diagnostic("too many named sections");
    named_name[++named_count] = name;
    return named_count;
}

void named_initializer(long slot, long id, long t, long alignment) {
    if (aggregate(t) && flexible[t]) diagnostic("initialized flexible struct");
    long bytes = symbol_size[id];
    /* AMD64 arrays of at least 16 bytes receive 16-byte alignment. */
    if (array_value[id] && bytes >= 16) alignment = 16;
    if (named_align[slot] < alignment) named_align[slot] = alignment;
    long offset = aligned(named_length[slot], alignment);
    named_length[slot] = offset + bytes;
    named_bytes += aligned(bytes, 8);
    if (named_bytes > 131072 - writable_size) diagnostic("initialized data too large");
    long start = 131072 - named_bytes;
    named_slot[id] = (char)slot;
    named_source[id] = start;
    address[id] = offset;
    initialize_slot(t, array_value[id], start, writable_data);
    for (long i = start; i < start + bytes; i += 8) {
        if (data_target[i / 8]) diagnostic("named section address initializer");
    }
}

/* Reserve the complete object before parsing any initializer. The
 * kernel linker resolves addresses in both file-backed sections. */
void global_initializer(long id, long t, long readonly, long alignment) {
    long bytes = symbol_size[id];
    if (aggregate(t) && flexible[t]) diagnostic("initialized flexible struct");
    if (readonly) {
        if (literal_alignment < alignment) literal_alignment = alignment;
        if (array_value[id] && byte_string(t)) {
            readonly_symbol[id] = 1;
            address[id] = constant_string(bytes, alignment);
            advance();
            return;
        }
        long start = aligned(literal_size, alignment);
        if (start > 131072 - bytes) diagnostic("literal pool full");
        while (literal_size < start) literal_byte(0);
        readonly_symbol[id] = 1;
        address[id] = start;
        literal_size += bytes;
        initialize_slot(t, array_value[id], start, literal);
    } else {
        if (writable_alignment < alignment) writable_alignment = alignment;
        long start = aligned(writable_size, alignment);
        if (start > 131072 - named_bytes - bytes) diagnostic("initialized data too large");
        writable_symbol[id] = 1;
        address[id] = start;
        writable_size = start + bytes;
        initialize_slot(t, array_value[id], start, writable_data);
    }
}

long object_alignment(void) {
    need('(');
    long requested = extent_expression(1);
    need(')');
    if (requested > 16 || (requested & (requested - 1))) diagnostic("invalid object alignment");
    return requested;
}

void compile(void) {
    advance();
    while (tok) {
        locals = 0;
        if (keyword("_Static_assert")) {
            static_assertion();
            continue;
        }
        if (keyword("typedef")) {
            long base = parse_type();
            long name = 0;
            if (tok == '(') base = grouped_declarator(base, &name);
            else name = name_token();
            if (global_type[name] || enumerator[name]) diagnostic("conflicting typedef");
            alias_type[name] = base;
            need(';');
            continue;
        }
        long sdk = system_source[token_start];
        long placed = keyword("__attribute__") ? section_attribute() : 0;
        long requested = keyword("_Alignas") ? object_alignment() : -1;
        long no_return = keyword("_Noreturn");
        long private_name = keyword("static");
        long inline_hint = private_name && keyword("inline");
        long external = keyword("extern");
        if (requested < 0 && keyword("_Alignas")) requested = object_alignment();
        if (!no_return) no_return = keyword("_Noreturn");
        long per_thread = keyword("_Thread_local");
        if (placed && (!private_name || external || per_thread)) diagnostic("expected static section object");
        if (requested >= 0 && (external || per_thread)) diagnostic("expected aligned object definition");
        long readonly = is_word("const");
        if (placed) {
            while (is_word("volatile") || is_word("const")) {
                if (is_word("const")) readonly = 1;
                advance();
            }
        }
        long is_enum = is_word("enum");
        file_enum = is_enum;
        long shared = base_type();
        file_enum = 0;
        if (!per_thread && (aggregate(shared) || (is_enum && shared == 6)) && take(';')) {
            if (placed) diagnostic("expected static section object");
            if (requested >= 0) diagnostic("expected aligned object definition");
            continue;
        }
        while (1) {
            long t = pointer_declarator(shared);
            long id = 0;
            if (tok == '(') t = grouped_declarator(t, &id);
            else id = name_token();
            if (enumerator[id]) diagnostic("conflicting enumerator");
            if (private_name && (external || (global_type[id] && !internal[id]))) diagnostic("conflicting linkage");
            if (private_name) internal[id] = 1;
            if (inline_hint && tok != '(') diagnostic("expected inline function");
            if (no_return && tok != '(') diagnostic("expected _Noreturn function");
            if (take('(')) {
                if (placed) diagnostic("expected static section object");
                if (requested >= 0) diagnostic("aligned function");
                if (per_thread) diagnostic("thread-local function");
                function(id, t, sdk);
                break;
            } else {
                long count = array_length(1);
                t = trailing_dimension(t);
                long init = !external && take('=');
                if (count < 0) {
                    if (!init) diagnostic("missing array initializer");
                    count = byte_string(t) ? literal_size - number_value : inferred_count();
                }
                if (global_type[id] && (global_type[id] != t || array_value[id] != count || tls_value[id] != per_thread))
                    diagnostic("conflicting global type");
                if (count && aggregate(t) && flexible[t]) diagnostic("array of flexible records");
                tls_value[id] = per_thread;
                global_type[id] = t;
                array_value[id] = count;
                if (!count) count = 1;
                symbol_size[id] = width(t) * count;
                if (!external) {
                    long alignment = alignment_of(t);
                    if (requested > 0) {
                        if (requested < alignment) diagnostic("weakened object alignment");
                        alignment = requested;
                    }
                    if (defined[id]) diagnostic("duplicate global");
                    defined[id] = 1;
                    if (placed) {
                        if (!init || (readonly && t == shared)) diagnostic("expected writable section initializer");
                        named_initializer(placed, id, t, alignment);
                    } else if (init) {
                        if (per_thread) diagnostic("initialized TLS unsupported");
                        /* A leading const on a pointer declaration qualifies the pointee. */
                        long constant = readonly && t == shared && (private_name || freestanding);
                        global_initializer(id, t, constant, alignment);
                    } else if (per_thread) {
                        if (alignment_of(t) > 8) diagnostic("unsupported TLS layout");
                        address[id] = tls_size;
                        tls_size = aligned(tls_size + symbol_size[id], 8);
                        if (tls_size > 65536) diagnostic("thread-local storage too large");
                    } else {
                        reserve_zero(id, alignment);
                    }
                }
                if (!take(',')) {
                    need(';');
                    break;
                }
            }
        }
    }
    long entry = intern("main", 4);
    if (!defined[entry]) return;
    if (internal[entry] || global_type[entry] != -2 ||
        (arity[entry] && (arity[entry] != 2 || signature[entry * PARAM_LIMIT] != 2 ||
         signature[entry * PARAM_LIMIT + 1] != 513))) diagnostic("expected int main(void) or int main(int argc, char **argv)");
}
