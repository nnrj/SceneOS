/* NASM source expansion. Keep the original bytes immutable and emit
 * ordinary lines plus their input line numbers for all layout passes.
 * Bound work even for repetitions that generate no instructions. */
long asm_macro_start[4096];
long asm_macro_end[4096];
long asm_macro_args[4096];
long asm_macro_line[4096];
long asm_arg_start[80];
long asm_arg_end[80];
long asm_work;

long asm_scan(long start, long end) {
    asm_pos = start;
    asm_end = start;
    while (start < end && raw[start] != '\n') {
        if (!raw[start]) diagnostic("zero byte in assembly");
        if (asm_end == start && raw[start] != ';') ++asm_end;
        ++start;
    }
    asm_work += start - asm_pos + 1;
    if (asm_work > 1048576) diagnostic("assembly expansion budget exceeded");
    return start < end ? start + 1 : start;
}

/* On return asm_pos is past the closing directive, asm_end marks the
 * end of the body, and line_no refers to the closing directive. */
void asm_block(long start, long end, long macro) {
    long level = 1;
    while (start < end) {
        ++line_no;
        long next = asm_scan(start, end);
        if (asm_take('%')) {
            if (macro ? asm_keyword("macro") : asm_keyword("rep")) ++level;
            else if (macro ? asm_keyword("endmacro") : asm_keyword("endrep")) {
                if (asm_peek()) diagnostic("unexpected assembly operand");
                if (!--level) {
                    asm_pos = next;
                    asm_end = start;
                    return;
                }
            }
        }
        start = next;
    }
    diagnostic("unterminated assembly block");
}

void asm_decimal(long n) {
    if (n < 0) {
        append_source('-');
        n = -n;
    }
    if (n >= 10) asm_decimal(n / 10);
    append_source((char)('0' + n % 10));
}

void asm_substitute(long args, long count) {
    long begin = output_size;
    while (asm_pos < asm_end) {
        char c = raw[asm_pos++];
        if (c == '%') {
            if (asm_pos == asm_end) diagnostic("missing macro argument");
            long marker = raw[asm_pos++];
            if (marker == '+') {
                while (output_size > begin && (source[output_size-1] == ' ' ||
                    source[output_size-1] == '\t')) --output_size;
                if (output_size == begin || !asm_peek()) diagnostic("invalid assembly concatenation");
            } else {
                long number = marker - '0';
                if (number < 1 || number > count) diagnostic("invalid macro argument");
                long index = args + number - 1;
                for (long i = asm_arg_start[index]; i < asm_arg_end[index]; ++i) append_source(raw[i]);
            }
        } else if (digit(c)) {
            /* A hex literal such as 0x12 is one token even if x12 is
             * also the name of an assigned constant. */
            append_source(c);
            while (asm_pos < asm_end && (digit(raw[asm_pos]) || letter(raw[asm_pos])))
                append_source(raw[asm_pos++]);
        } else if (letter(c) || c == '.') {
            long at = asm_pos - 1;
            asm_pos = at;
            long id = asm_word();
            if (asm_assigned[id]) asm_decimal(asm_value[id]);
            else while (at < asm_pos) append_source(raw[at++]);
        } else append_source(c);
    }
}

void asm_invoke(long id, long nesting) {
    long n = asm_macro_args[id];
    long slot = nesting * 10;
    for (long i = 0; i < n; ++i) {
        if (i) asm_need(',');
        long p = blanks(asm_pos, asm_end);
        asm_pos = p;
        while (asm_pos < asm_end && raw[asm_pos] != ',') ++asm_pos;
        long end = asm_pos;
        while (end > p && (raw[end-1] == ' ' || raw[end-1] == '\t' || raw[end-1] == '\r')) --end;
        if (end == p) diagnostic("missing macro argument");
        asm_arg_start[slot+i] = p;
        asm_arg_end[slot+i] = end;
    }
    if (asm_peek()) diagnostic("unexpected macro argument");
    line_no = asm_macro_line[id];
    asm_range(asm_macro_start[id], asm_macro_end[id], nesting + 1, slot, n);
}

/* Stage only invocations in the unused tail of raw so macro arguments
 * remain valid while the body expands, including nested calls. */
void asm_output(long nesting, long args, long count) {
    long start = output_size;
    asm_substitute(args, count);
    if (output_size == start) return;
    long length = output_size - start;
    if (length > 262144 - raw_end) diagnostic("assembly line too long");
    memcpy(raw + raw_end, source + start, (size_t)length);
    asm_pos = raw_end;
    asm_end = raw_end + length;
    long id = letter(asm_peek()) ? asm_word() : 0;
    if (!asm_macro_start[id]) {
        append_source('\n');
        return;
    }
    if (nesting >= 8) diagnostic("assembly nesting limit");
    output_size = start;
    raw_end += length;
    long saved = line_no;
    asm_invoke(id, nesting);
    line_no = saved;
    raw_end -= length;
}

void asm_range(long start, long end, long nesting, long args, long count) {
    if (nesting > 8) diagnostic("assembly nesting limit");
    long base = conditional_depth;
    if (++asm_work > 1048576) diagnostic("assembly expansion budget exceeded");
    while (start < end) {
        start = asm_scan(start, end);
        if (!asm_take('%')) {
            if (enabled) asm_output(nesting, args, count);
        } else if (asm_keyword("macro")) {
            long id = asm_word();
            long n = asm_integer();
            if (nesting || n < 0 || n > 9 || asm_peek()) diagnostic("invalid assembly macro");
            long first = line_no + 1;
            asm_block(start, end, 1);
            if (enabled) {
                if (asm_macro_start[id] || asm_assigned[id]) diagnostic("duplicate assembly macro");
                asm_macro_start[id] = start;
                asm_macro_end[id] = asm_end;
                asm_macro_args[id] = n;
                asm_macro_line[id] = first;
            }
            start = asm_pos;
        } else if (asm_keyword("rep")) {
            long repeats = enabled ? asm_expression(1) : 0;
            if (repeats < 0 || repeats > 4096 || (enabled && asm_peek()))
                diagnostic("invalid assembly repetition");
            long first = line_no + 1;
            asm_block(start, end, 0);
            long stop = asm_end;
            long next = asm_pos;
            long last = line_no;
            for (long i = 0; i < repeats; ++i) {
                line_no = first;
                asm_range(start, stop, nesting + 1, args, count);
            }
            start = next;
            line_no = last;
        } else {
            long negate = asm_keyword("ifndef");
            if (negate || asm_keyword("ifdef")) {
                if (conditional_depth == 32) diagnostic("conditional depth limit");
                long found = asm_word() == asm_define;
                conditional_stack[conditional_depth++] = enabled;
                enabled = enabled && (negate != found);
            } else if (asm_keyword("endif")) {
                if (conditional_depth == base) diagnostic("unmatched assembly endif");
                enabled = conditional_stack[--conditional_depth] & 1;
            } else if (asm_keyword("else")) {
                if (conditional_depth == base || (conditional_stack[conditional_depth-1] & 2))
                    diagnostic("unmatched assembly else");
                long parent = conditional_stack[conditional_depth-1];
                conditional_stack[conditional_depth-1] = parent | 2;
                enabled = parent && !enabled;
            } else if (!enabled) asm_pos = asm_end;
            else if (asm_keyword("assign")) {
                long id = asm_word();
                if (asm_macro_start[id]) diagnostic("duplicate assembly macro");
                asm_value[id] = asm_expression(1);
                asm_assigned[id] = 1;
            } else diagnostic("unsupported assembly directive");
            if (asm_peek()) diagnostic("unexpected assembly operand");
        }
        ++line_no;
    }
    if (conditional_depth != base) diagnostic("unterminated assembly conditional");
}
