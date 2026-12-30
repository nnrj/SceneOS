/* Tokenize a NASM-style line separately from C. The instruction parser
 * reuses the object writer and the same checked emitter as C. */
long asm_pos;
long asm_end;
long asm_parent;
long asm_export[4096];
long asm_extern[4096];
long asm_define;
long asm_section;

long asm_peek(void) {
    asm_pos = blanks(asm_pos, asm_end);
    return asm_pos < asm_end ? raw[asm_pos] : 0;
}

long asm_take(long c) {
    if (asm_peek() != c) return 0;
    asm_pos++;
    return 1;
}

void asm_need(long c) {
    if (!asm_take(c)) diagnostic("expected assembly delimiter");
}

long asm_word(void) {
    long c = asm_peek();
    if (!letter(c) && c != '.') diagnostic("assembly name required");
    long at = asm_pos++;
    while (asm_pos < asm_end && (letter(raw[asm_pos]) || digit(raw[asm_pos]) ||
        raw[asm_pos] == '.')) ++asm_pos;
    return intern(raw + at, asm_pos - at);
}

long asm_keyword(char *word) {
    long at = asm_pos;
    if (letter(asm_peek()) && !strcmp(spelling[asm_word()], word)) return 1;
    asm_pos = at;
    return 0;
}

long asm_label(long id) {
    if (spelling[id][0] != '.') return id;
    if (!asm_parent) diagnostic("unscoped local label");
    char name[512];
    size_t n = strlen(spelling[asm_parent]);
    size_t m = strlen(spelling[id]);
    if (n + m >= sizeof(name)) diagnostic("assembly name too long");
    memcpy(name, spelling[asm_parent], n);
    memcpy(name + n, spelling[id], m);
    return intern(name, (long)(n + m));
}

long asm_integer(void) {
    long negative = asm_take('-');
    long base = 10;
    if (digit(asm_peek()) && asm_pos + 1 < asm_end && raw[asm_pos] == '0' &&
        (raw[asm_pos + 1] == 'x' || raw[asm_pos + 1] == 'X')) {
        base = 16;
        asm_pos += 2;
    }
    long start = asm_pos;
    long n = 0;
    while (asm_pos < asm_end && hex_value(raw[asm_pos]) < base) {
        n = base * n + hex_value(raw[asm_pos++]);
        if (n > 4294967295) diagnostic("assembly immediate too large");
    }
    if (asm_pos == start || (negative && n > 2147483648)) diagnostic("assembly integer expected");
    return negative ? -n : n;
}

/* Small constant expressions used by the NASM sources. Check each
 * operation before accepting the displacement or immediate. */
long asm_assigned[4096];
long asm_value[4096];
long asm_expression(long priority) {
    descend();
    long n = 0;
    if (asm_take('(')) {
        n = asm_expression(1);
        asm_need(')');
    } else if (letter(asm_peek())) {
        long id = asm_word();
        if (!asm_assigned[id]) diagnostic("unknown assembly constant");
        n = asm_value[id];
    } else n = asm_integer();
    while (1) {
        long op = asm_peek();
        long rank = op == '*' ? 2 : op == '+' || op == '-' ? 1 : 0;
        if (rank < priority) break;
        ++asm_pos;
        long v = asm_expression(rank + 1);
        if (op == '*') {
            if (n > 2147483647 && v > 2147483647) diagnostic("assembly expression overflow");
            n *= v;
        } else if (op == '+') n += v;
        else n -= v;
        if (n < -2147483648 || n > 4294967295) diagnostic("assembly expression overflow");
    }
    --depth;
    return n;
}

/* GPR number in bits 0..3, width class (16,32,64) in higher bits. */
long asm_register(long id) {
    char *s = spelling[id];
    char *list = "ax\0cx\0dx\0bx\0sp\0bp\0si\0di\0";
    if (s[0] == 'r' && digit(s[1])) {
        long r = s[1] - '0';
        long i = 2;
        if (digit(s[i])) {
            r = r * 10 + s[i++] - '0';
        }
        if (r < 8 || r > 15 || s[1] == '0') diagnostic("invalid extended register");
        if (!s[i]) return 48 + r;
        if (!s[i+1] && s[i] == 'd') return 32 + r;
        if (!s[i+1] && s[i] == 'w') return 16 + r;
    }
    long w = 16;
    if (*s == 'e' || *s == 'r') {
        w = *s == 'e' ? 32 : 48;
        ++s;
    }
    for (long i = 0; i < 8; ++i) {
        if (!strcmp(s, list + 3*i)) return w + i;
    }
    diagnostic("assembly register expected");
    return 0;
}

void asm_prefix(long width_code, long reg, long base) {
    if (width_code == 16) emit(0x66);
    long rex = 0x40;
    if (width_code == 48) rex |= 8;
    if (reg & 8) rex |= 4;
    if (base & 8) rex |= 1;
    if (rex != 0x40) emit(rex);
}

void asm_modrm(long mode, long reg, long base) {
    emit(mode * 64 + (reg & 7) * 8 + (base & 7));
}

void asm_imm(long size, long n) {
    if (size == 1 && (n < -128 || n > 255)) diagnostic("byte immediate overflow");
    if (size == 2 && (n < -32768 || n > 65535)) diagnostic("word immediate overflow");
    while (size--) {
        emit(n);
        n = n >> 8;
    }
}

long asm_short(long n) {
    return n >= -128 && n <= 127;
}

/* op > 255 denotes a two-byte opcode in the 0f map. */
void asm_memory(long op, long reg, long w) {
    asm_need('[');
    if (asm_keyword("rel") || asm_peek() == '.') {
        long id = asm_label(asm_word());
        asm_need(']');
        asm_prefix(w, reg, 0);
        if (op > 255) emit(0x0f);
        emit(op);
        asm_modrm(0, reg, 5);
        reference(6, id);
        return;
    }
    long base = asm_register(asm_word());
    if (base < 48) diagnostic("64-bit base register required");
    long disp = 0;
    if (asm_take('+') || asm_peek() == '-') disp = asm_expression(1);
    if (disp > 2147483647) diagnostic("address displacement overflow");
    asm_need(']');
    long mode = 0;
    if (disp || (base & 7) == 5) mode = asm_short(disp) ? 1 : 2;
    asm_prefix(w, reg, base);
    if (op > 255) emit(0x0f);
    emit(op);
    asm_modrm(mode, reg, base);
    if ((base & 7) == 4) emit(0x24);
    if (mode) asm_imm(mode == 1 ? 1 : 4, disp);
}

long asm_segment(char *s) {
    if (!strcmp(s, "es")) return 0;
    if (!strcmp(s, "ss")) return 2;
    if (!strcmp(s, "ds")) return 3;
    if (!strcmp(s, "fs")) return 4;
    if (!strcmp(s, "gs")) return 5;
    return -1;
}

void asm_binary(long op) {
    if (asm_peek() == '[') {
        long saved = asm_pos;
        while (asm_peek() && asm_peek() != ']') ++asm_pos;
        asm_need(']');
        asm_need(',');
        long src = asm_word();
        long segment = asm_segment(spelling[src]);
        long reg = segment >= 0 ? segment : asm_register(src);
        long end = asm_pos;
        asm_pos = saved;
        if (segment >= 0 && op != 0x89) diagnostic("invalid segment operation");
        asm_memory(segment >= 0 ? 0x8c : op, reg, reg & 48);
        asm_pos = end;
        return;
    }
    long dst_id = asm_word();
    asm_need(',');
    long segment_id = asm_segment(spelling[dst_id]);
    if (op == 0x89 && (segment_id >= 0 || !strcmp(spelling[dst_id], "cr3"))) {
        if (segment_id >= 0 && asm_peek() == '[') {
            asm_memory(0x8e, segment_id, 0);
            return;
        }
        long src = asm_register(asm_word());
        if (segment_id >= 0) {
            if ((src & 48) != 16) diagnostic("segment source width");
            asm_prefix(0, segment_id, src);
            emit(0x8e);
            asm_modrm(3, segment_id, src);
        } else {
            if ((src & 48) != 48) diagnostic("control register width");
            asm_prefix(0, 3, src);
            pair(0x0f, 0x22);
            asm_modrm(3, 3, src);
        }
        return;
    }
    long dst = asm_register(dst_id);
    long w = dst & 48;
    if (asm_peek() == '[') {
        asm_memory(op + 2, dst, w);
        return;
    }
    if (digit(asm_peek()) || asm_peek() == '-' || asm_peek() == '(') {
        long n = asm_expression(1);
        if (op == 0x89) {
            if (w == 48 && n < 0) {
                asm_prefix(w, 0, dst);
                emit(0xc7);
                asm_modrm(3, 0, dst);
            } else {
                asm_prefix(w == 48 ? 32 : w, 0, dst);
                emit(0xb8 + (dst & 7));
            }
            asm_imm(w == 16 ? 2 : 4, n);
        } else {
            if (w == 48 && n > 2147483647) diagnostic("signed immediate overflow");
            asm_prefix(w, 0, dst);
            emit(asm_short(n) ? 0x83 : 0x81);
            asm_modrm(3, (op - 1) / 8, dst);
            asm_imm(asm_short(n) ? 1 : w == 16 ? 2 : 4, n);
        }
        return;
    }
    long src = asm_register(asm_word());
    if (w != (src & 48)) diagnostic("assembly operand width mismatch");
    asm_prefix(w, src, dst);
    emit(op);
    asm_modrm(3, src, dst);
}

void asm_stack(long pop) {
    if (asm_keyword("qword") || digit(asm_peek()) || asm_peek() == '-' || asm_peek() == '(') {
        if (pop) diagnostic("invalid pop");
        long n = asm_expression(1);
        if (n > 2147483647) diagnostic("signed immediate overflow");
        emit(asm_short(n) ? 0x6a : 0x68);
        asm_imm(asm_short(n) ? 1 : 4, n);
        return;
    }
    long r = asm_register(asm_word());
    if (r < 48) diagnostic("64-bit stack operand required");
    asm_prefix(0, 0, r);
    emit((pop ? 0x58 : 0x50) + (r & 7));
}

/* Begin with two-byte branches. A pass only widens branches, so
 * distances spanning an instruction that grew are checked again. */
char asm_near[32768];
long asm_jumps;
void asm_jump(long condition) {
    long id = asm_label(asm_word());
    if (condition != -2) {
        if (asm_jumps == 32768) diagnostic("too many assembly branches");
        if (!asm_near[asm_jumps++]) {
            emit(condition == -1 ? 0xeb : 0x70 + condition);
            if (fixes == 32768) diagnostic("too many references");
            fix_pc[fixes] = pc;
            fix_kind[fixes] = 9;
            fix_target[fixes++] = id;
            emit(0);
            return;
        }
    }
    if (condition == -2) emit(0xe8);
    else if (condition == -1) emit(0xe9);
    else pair(0x0f, 0x80 + condition);
    reference(condition == -2 ? 3 : 10, id);
}

void asm_instruction(char *op) {
    if (!strcmp(op, "mov")) asm_binary(0x89);
    else if (!strcmp(op, "xor")) asm_binary(0x31);
    else if (!strcmp(op, "add")) asm_binary(0x01);
    else if (!strcmp(op, "sub")) asm_binary(0x29);
    else if (!strcmp(op, "or")) asm_binary(0x09);
    else if (!strcmp(op, "and")) asm_binary(0x21);
    else if (!strcmp(op, "cmp")) asm_binary(0x39);
    else if (!strcmp(op, "push")) asm_stack(0);
    else if (!strcmp(op, "pop")) asm_stack(1);
    else if (!strcmp(op, "call")) asm_jump(-2);
    else if (!strcmp(op, "jmp")) asm_jump(-1);
    else if (!strcmp(op, "je") || !strcmp(op, "jz")) asm_jump(4);
    else if (!strcmp(op, "jne") || !strcmp(op, "jnz")) asm_jump(5);
    else if (!strcmp(op, "jl")) asm_jump(12);
    else if (!strcmp(op, "jge")) asm_jump(13);
    else if (!strcmp(op, "jle")) asm_jump(14);
    else if (!strcmp(op, "jg")) asm_jump(15);
    else if (!strcmp(op, "lea")) {
        long reg = asm_register(asm_word());
        asm_need(',');
        asm_memory(0x8d, reg, reg & 48);
    } else if (!strcmp(op, "inc") || !strcmp(op, "dec")) {
        long r = asm_register(asm_word());
        asm_prefix(r & 48, 0, r);
        emit(0xff);
        asm_modrm(3, *op == 'd', r);
    } else if (!strcmp(op, "shl") || !strcmp(op, "shr") || !strcmp(op, "sar")) {
        long r = asm_register(asm_word());
        asm_need(',');
        long amount = asm_integer();
        if (amount < 0 || amount > 255) diagnostic("bad shift count");
        asm_prefix(r & 48, 0, r);
        emit(amount == 1 ? 0xd1 : 0xc1);
        asm_modrm(3, op[1] == 'a' ? 7 : op[2] == 'l' ? 4 : 5, r);
        if (amount != 1) emit(amount);
    } else if (!strcmp(op, "rep")) {
        emit(0xf3);
        if (asm_keyword("movsq")) pair(0x48, 0xa5);
        else if (asm_keyword("stosq")) pair(0x48, 0xab);
        else if (asm_keyword("movsb")) emit(0xa4);
        else if (asm_keyword("stosb")) emit(0xaa);
        else diagnostic("unsupported repeat operation");
    } else if (!strcmp(op, "int")) {
        long n = asm_integer();
        if (n < 0 || n > 255) diagnostic("interrupt vector out of range");
        pair(0xcd, n);
    } else if (!strcmp(op, "ltr")) {
        long r = asm_register(asm_word());
        if ((r & 48) != 16) diagnostic("task register width");
        asm_prefix(0, 0, r);
        pair(0x0f, 0x00);
        asm_modrm(3, 3, r);
    } else if (!strcmp(op, "lgdt")) asm_memory(0x101, 2, 0);
    else if (!strcmp(op, "lidt")) asm_memory(0x101, 3, 0);
    else if (!strcmp(op, "fxsave64")) asm_memory(0x1ae, 0, 48);
    else if (!strcmp(op, "fxrstor64")) asm_memory(0x1ae, 1, 48);
    else if (!strcmp(op, "fninit")) pair(0xdb, 0xe3);
    else if (!strcmp(op, "test")) {
        if (!asm_keyword("byte")) diagnostic("expected byte operand");
        long before = fixes;
        asm_memory(0xf6, 0, 0);
        if (fixes != before) diagnostic("test requires base register");
        asm_need(',');
        asm_imm(1, asm_expression(1));
    } else if (!strcmp(op, "wrmsr")) pair(0x0f, 0x30);
    else if (!strcmp(op, "rdmsr")) pair(0x0f, 0x32);
    else if (!strcmp(op, "cli")) emit(0xfa);
    else if (!strcmp(op, "sti")) emit(0xfb);
    else if (!strcmp(op, "cld")) emit(0xfc);
    else if (!strcmp(op, "hlt")) emit(0xf4);
    else if (!strcmp(op, "nop")) emit(0x90);
    else if (!strcmp(op, "ud2")) pair(0x0f, 0x0b);
    else if (!strcmp(op, "ret")) emit(0xc3);
    else if (!strcmp(op, "retfq")) pair(0x48, 0xcb);
    else if (!strcmp(op, "iretq")) pair(0x48, 0xcf);
    else diagnostic("unsupported assembly instruction");
}

void asm_record(long id) {
    if (spelling[id][0] == '.') id = asm_label(id);
    else asm_parent = id;
    if (defined[id] || asm_extern[id]) diagnostic("conflicting assembly label");
    defined[id] = 1;
    asm_ro[id] = asm_section == 2;
    global_type[id] = asm_ro[id] ? 2 : -2;
    address[id] = asm_ro[id] ? literal_size : pc;
}

void asm_line(void) {
    if (!asm_peek()) return;
    long id = asm_word();
    char *name = spelling[id];
    if (!strcmp(name, "bits")) {
        if (asm_integer() != 64) diagnostic("only bits 64 supported");
    } else if (!strcmp(name, "default")) {
        if (!asm_keyword("rel")) diagnostic("expected default rel");
    } else if (!strcmp(name, "section")) {
        char *section = spelling[asm_word()];
        if (!strcmp(section, ".text")) asm_section = 1;
        else if (!strcmp(section, ".rodata")) asm_section = 2;
        else diagnostic("unsupported assembly section");
    } else if (!strcmp(name, "global") || !strcmp(name, "extern")) {
        long label = symbol_name(spelling[asm_word()]);
        if (*name == 'g') {
            if (asm_extern[label]) diagnostic("conflicting assembly global");
            asm_export[label] = 1;
        } else {
            if (defined[label] || asm_export[label]) diagnostic("conflicting assembly extern");
            asm_extern[label] = 1;
            global_type[label] = -2;
        }
    } else {
        if (!asm_section) diagnostic("assembly section required");
        if (asm_take(':')) {
            asm_record(id);
            if (!asm_peek()) return;
            name = spelling[asm_word()];
        }
        if (asm_section == 1) asm_instruction(name);
        else {
            if (strcmp(name, "dq")) diagnostic("expected dq in read-only data");
            if (literal_size >= 131072) diagnostic("assembly table too large");
            literal_alignment = 4;
            ro_target[literal_size / 8] = asm_label(asm_word());
            for (long i = 0; i < 8; ++i) literal_byte(0);
        }
    }
}

/* The macro scanner produces a bounded list of ordinary lines. Reparse
 * those lines, never the macro definitions, during branch relaxation. */
void asm_range(long start, long end, long nesting, long args, long count);
long asm_pass(void) {
    pc = 0;
    fixes = 0;
    asm_parent = 0;
    asm_section = 0;
    asm_jumps = 0;
    literal_size = 0;
    memset(defined, 0, sizeof(defined));
    memset(asm_export, 0, sizeof(asm_export));
    memset(asm_extern, 0, sizeof(asm_extern));
    long start = 0;
    while (start < raw_end) {
        line_no = source_line[start];
        asm_pos = start;
        asm_end = start;
        while (asm_end < raw_end && raw[asm_end] != '\n') ++asm_end;
        asm_line();
        if (asm_peek()) diagnostic("unexpected assembly operand");
        start = asm_end + 1;
    }
    if (!pc) diagnostic("empty assembly code");
    for (long id = 1; id <= name_count; ++id) {
        if (asm_export[id] && (!defined[id] || address[id] == (asm_ro[id] ? literal_size : pc)))
            diagnostic("missing assembly global");
        if (defined[id] && !asm_export[id]) internal[id] = 1;
    }
    for (long i = 0; i < literal_size / 8; ++i) {
        long id = ro_target[i];
        if (!defined[id] || asm_ro[id] || address[id] >= pc) diagnostic("invalid assembly table target");
    }
    long retained = 0;
    long changed = 0;
    long branch_id = 0;
    for (long i = 0; i < fixes; ++i) {
        long id = fix_target[i];
        long at = fix_pc[i];
        long kind = fix_kind[i];
        if (defined[id] && asm_ro[id]) diagnostic("invalid assembly code target");
        if (kind == 9) {
            long delta = address[id] - at - 1;
            if (defined[id] && asm_short(delta)) code[at] = (char)delta;
            else {
                asm_near[branch_id] = 1;
                changed = 1;
            }
            ++branch_id;
            continue;
        }
        if (kind == 10) ++branch_id;
        if (defined[id]) bind(at, address[id]);
        else {
            if (!asm_extern[id] || (kind != 3 && kind != 10)) diagnostic("undefined assembly label");
            fix_pc[retained] = at;
            fix_kind[retained] = 3;
            fix_target[retained++] = id;
        }
    }
    fixes = retained;
    return changed;
}

void assemble(char *path, char *option, long revision) {
    if (option) asm_define = symbol_name(option);
    revision_id = revision;
    read_source(path);
    enabled = 1;
    asm_range(0, raw_end, 0, 0, 0);
    raw_end = output_size;
    memcpy(raw, source, (size_t)raw_end);
    for (long pass = 0; pass < 64; ++pass) {
        if (!asm_pass()) return;
    }
    diagnostic("assembly branch relaxation limit");
}
