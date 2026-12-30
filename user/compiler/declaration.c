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
    else if (tok == 258 && enumerator[identifier] && !lookup(identifier)) {
        n = enum_value[identifier];
        advance();
    } else {
        if (tok != 256 || number_value < 0 || number_value > 2147483647) diagnostic("invalid array bound");
        n = number_value;
        advance();
    }
    while (precedence(tok) >= priority && (precedence(tok) >= 9 ||
            tok == '&' || tok == '|' || tok == '^')) {
        long op = tok;
        advance();
        long rhs = extent_expression(precedence(op) + 1);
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

/* Named enums with nonnegative int constants use the target's unsigned
 * 32-bit storage. Keep enumerators in the file-scope ordinary namespace. */
long file_enum;
long enum_type(void) {
    long id = name_token();
    if (!take('{')) {
        if (tag_type[id] != 6) diagnostic("unknown enum");
        return 6;
    }
    if (tag_type[id] || !file_enum || depth || layout_depth) diagnostic("invalid enum definition");
    tag_type[id] = 6;
    long n = 0;
    while (1) {
        long item = name_token();
        if (enumerator[item] || global_type[item]) diagnostic("duplicate enumerator");
        if (take('=')) n = extent_expression(1);
        if (n > 2147483647) diagnostic("enum value out of range");
        enum_value[item] = n++;
        enumerator[item] = 1;
        if (take('}')) break;
        need(',');
        if (take('}')) break;
    }
    return 6;
}

long array_bound(void) {
    if (!take('[')) return 0;
    long count = extent_expression(1);
    if (count < 1 || count > 8388608) diagnostic("invalid array bound");
    need(']');
    return count;
}

void initialize_array(long t, long count) {
    need('{');
    long i = 0;
    long bytes = width(t);
    while (!take('}')) {
        if (i == count) diagnostic("too many array initializers");
        local_address(frame - i * bytes);
        push_value();
        operand(expression(1));
        store_at(t);
        i++;
        if (take('}')) break;
        need(',');
    }
    if (i < count) {
        local_address(frame - i * bytes);
        wide(0x89, 0xc7); /* mov rdi, rax */
        emit(0xb9);
        displacement(bytes * (count - i));
        pair(0x31, 0xc0);
        pair(0xf3, 0xaa); /* rep stosb */
    }
}

void declaration(void) {
    long t = parse_type();
    long id = name_token();
    long count = array_bound();
    local(id, t, count);
    if (take('=')) {
        if (count) initialize_array(t, count);
        else {
            local_address(frame);
            push_value();
            operand(expression(1));
            store_at(t);
        }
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
void block(void) {
    need('{');
    long previous = scope;
    scope = locals;
    while (!take('}')) {
        if (type_start()) declaration();
        else statement();
    }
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
    while (exit_count > mark) {
        exit_count = exit_count - 1;
        bind(breaks[exit_count], pc);
    }
    loops = loops - 1;
    loop_top = old_top;
}

void parse_statement(void) {
    if (tok == '{') block();
    else if (keyword("return")) {
        if (return_type != 4) {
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
        if (type_start()) declaration();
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
            value(expression(1));
            need(')');
        }
        bind(jump(), test);
        bind(body, pc);
        loop_body(step, limit);
        locals = scope;
        scope = previous;
    } else if (keyword("break")) {
        if (!loops || exit_count >= 4096) diagnostic("invalid break");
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
    if (aggregate(ret)) diagnostic("struct result unsupported");
    long i = 0;
    locals = 0;
    scope = 0;
    frame = 0;
    if (!take(')')) {
        while (1) {
            long t = parse_type();
            if (t == 4 && !i && take(')')) break;
            if (i == 6) diagnostic("at most six parameters");
            long parameter = name_token();
            if (tok == '[') {
                array_bound();
                t = t + 256;
            }
            if (aggregate(t)) diagnostic("struct parameter unsupported");
            if (global_type[id] && signature[id * 6 + i] != t) diagnostic("parameter mismatch");
            signature[id * 6 + i] = t;
            local(parameter, t, 0);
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
    if (defined[id]) diagnostic("function defined twice");
    defined[id] = 1;
    address[id] = pc;
    return_type = ret;
    emit(0x55);
    wide(0x89, 0xe5);
    wide(0x81, 0xec);
    long prologue = displacement(0);
    i = 0;
    while (i < locals) {
        save_parameter(i, local_slot[i + 1]);
        i = i + 1;
    }
    need('{');
    while (!take('}')) {
        if (type_start()) declaration();
        else statement();
    }
    pair(0x31, 0xc0);
    pair(0xc9, 0xc3);
    little(code + prologue, 4, (frame + 15) & -16);
    symbol_size[id] = pc - address[id];
}

void compile(void) {
    advance();
    while (tok) {
        locals = 0;
        if (keyword("_Static_assert")) {
            need('(');
            if (!keyword("sizeof")) diagnostic("expected sizeof assertion");
            need('(');
            long actual = width(parse_type());
            need(')');
            need('=' * 257);
            if (tok != 256 || number_value != actual) diagnostic("size assertion failed");
            advance();
            /* A successful assertion has no run-time string object. */
            long saved_literals = literal_size;
            need(',');
            need(257);
            literal_size = saved_literals;
            need(')');
            need(';');
            continue;
        }
        long sdk = system_source[token_start];
        keyword("_Noreturn");
        long private_name = keyword("static");
        long external = keyword("extern");
        long per_thread = keyword("_Thread_local");
        long is_enum = is_word("enum");
        file_enum = is_enum;
        long t = parse_type();
        file_enum = 0;
        if (!per_thread && (aggregate(t) || (is_enum && t == 6)) && take(';')) continue;
        long id = name_token();
        if (enumerator[id]) diagnostic("conflicting enumerator");
        if (private_name && (external || (global_type[id] && !internal[id]))) diagnostic("conflicting linkage");
        if (private_name) internal[id] = 1;
        if (take('(')) {
            if (per_thread) diagnostic("thread-local function");
            function(id, t, sdk);
        } else {
            long count = array_bound();
            if (global_type[id] && (global_type[id] != t || array_value[id] != count || tls_value[id] != per_thread))
                diagnostic("conflicting global type");
            tls_value[id] = per_thread;
            global_type[id] = t;
            array_value[id] = count;
            if (!count) count = 1;
            symbol_size[id] = width(t) * count;
            if (!external) {
                if (defined[id]) diagnostic("duplicate global");
                defined[id] = 1;
                if (per_thread) {
                    address[id] = tls_size;
                    tls_size = aligned(tls_size + symbol_size[id], 8);
                    if (tls_size > 65536) diagnostic("thread-local storage too large");
                } else {
                    address[id] = zero_size;
                    zero_size = aligned(zero_size + symbol_size[id], 8);
                    if (zero_size > 12582912) diagnostic("global storage too large");
                }
            }
            need(';');
        }
    }
    long entry = intern("main", 4);
    if (!defined[entry]) return;
    if (internal[entry] || global_type[entry] != -2 ||
        (arity[entry] && (arity[entry] != 2 || signature[entry * 6] != 2 ||
         signature[entry * 6 + 1] != 513))) diagnostic("expected int main(void) or int main(int argc, char **argv)");
}
