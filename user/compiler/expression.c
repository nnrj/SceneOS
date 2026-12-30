/* The result of an array expression normally decays to a pointer.
 * Keep its original size for sizeof. Discard all code and imports from
 * an unevaluated operand, including calls in an index or argument. */
long array_bytes;
long object_size(void) {
    long saved_literals = literal_size;
    need('(');
    long size = 0;
    if (type_start()) size = width(parse_type());
    else {
        long saved_pc = pc;
        long saved_fixes = fixes;
        long saved_frame = frame;
        long t = expression(1);
        if (array_bytes < 0) diagnostic("sizeof flexible array");
        if (array_bytes) size = array_bytes;
        else size = width(t < 0 ? -t : t);
        pc = saved_pc;
        fixes = saved_fixes;
        frame = saved_frame;
    }
    literal_size = saved_literals;
    need(')');
    return size;
}

long type_alignment(void) {
    need('(');
    long t = parse_type();
    need(')');
    if (aggregate(t) && !record_align[t]) diagnostic("incomplete type");
    return alignment_of(t);
}

/* The freestanding stddef.h is built into cc. Use the layout already
 * computed for member access, including packed and anonymous members. */
long member_offset(void) {
    need('(');
    long t = parse_type();
    need(',');
    long offset = 0;
    while (1) {
        if (!aggregate(t) || !record_bytes[t]) diagnostic("offsetof requires complete struct");
        long i = member(t, name_token());
        if (!i) diagnostic("unknown offsetof member");
        offset += field_offset[i];
        if (!take('.')) break;
        if (field_array[i]) diagnostic("expected nested record");
        t = field_type[i];
    }
    need(')');
    return offset;
}

long update_value(long type, long op, long postfix) {
    if (type >= 0) diagnostic("update requires lvalue");
    push_value();
    long t = operand(type);
    long delta = 1;
    if (callback(t)) diagnostic("invalid callback arithmetic");
    if (t >= 256) delta = width(t - 256);
    if (op == '-' * 257) delta = -delta;
    if (postfix) wide(0x89, 0xc2);
    pair(0x48, 5);
    displacement(delta);
    store_at(t);
    if (postfix) wide(0x89, 0xd0);
    return t;
}

/* A struct expression carries its address. Assignment evaluates both
 * operands before copying, even if the initializer reads the destination. */
void assign_value(long to, long from) {
    if (aggregate(to)) {
        if (from != -to && from != to) diagnostic("incompatible struct assignment");
        wide(0x89, 0xc6); /* mov rsi, rax */
        emit(0x5f); /* pop rdi */
        --stacked;
        wide(0x89, 0xf8); /* mov rax, rdi */
        emit(0xb9);
        displacement(width(to));
        pair(0xf3, 0xa4); /* rep movsb */
        return;
    }
    long rhs = operand(from);
    check_pointer(to, rhs);
    store_at(to);
}

void initialize_record(long t, long offset, char *image);

/* Aligned integers and byte flags in ordinary cacheable RAM. Code is emitted
 * in evaluation order. On AMD64 an ordinary load acquires and an ordinary
 * store releases. Sequentially consistent stores use locked exchange. */
long atomic_order(void) {
    if (tok != 256 || number_value < 0 || number_value > 5) diagnostic("invalid memory order");
    long order = number_value;
    advance();
    return order;
}

/* LOCK, when needed, precedes this operand-size or REX prefix. */
void atomic_width(long bytes) {
    if (bytes == 2) emit(0x66);
    if (bytes == 8) emit(0x48);
}

long atomic_builtin(long operation) {
    long ptr = operand(expression(1));
    long t = ptr - 256;
    if (callback(t)) {
        if (operation != 1 && operation != 2) diagnostic("invalid callback atomic operation");
    } else if (t == 10) {
        if (operation != 1 && operation != 2 && operation != 5) diagnostic("invalid boolean atomic operation");
    } else if (t < 1 || t > 9 || t == 4) diagnostic("expected integer or boolean atomic pointer");
    need(',');
    if (operation == 1) {
        long order = atomic_order();
        if (order == 3 || order == 4) diagnostic("invalid load order");
        need(')');
        return value(-t);
    }
    push_value();
    if (operation == 3) {
        if (operand(expression(1)) != ptr) diagnostic("atomic expected type mismatch");
        push_value();
        need(',');
    }
    if (callback(t)) {
        if (tok == 256 && !number_value) {
            constant(0);
            advance();
        } else if (operand(expression(1)) != t) diagnostic("incompatible callback");
    } else if (operand(expression(1)) >= 256) diagnostic("expected atomic integer");
    narrow(t);
    need(',');
    long bytes = width(t);
    if (operation == 4 || operation == 6 || operation == 7) {
        atomic_order();
        need(')');
        emit(0x59); /* pop rcx */
        --stacked;
        if (operation == 7) {
            /* Compute old | mask in RDI. A failed CMPXCHG updates RAX
             * with the observed value, so retry without losing the mask. */
            wide(0x89, 0xc2);
            atomic_width(bytes);
            pair(bytes == 1 ? 0x8a : 0x8b, 1);
            long retry = pc;
            wide(0x89, 0xc7);
            wide(0x09, 0xd7);
            emit(0xf0);
            if (bytes == 1) emit(0x40); /* select DIL instead of BH */
            atomic_width(bytes);
            pair(0x0f, bytes == 1 ? 0xb0 : 0xb1);
            emit(0x39);
            pair(0x0f, 0x85);
            bind(displacement(0), retry);
            narrow(t);
            return t;
        }
        if (operation == 6) wide(0xf7, 0xd8); /* fetch_sub adds the modular negative */
        emit(0xf0);
        atomic_width(bytes);
        pair(0x0f, bytes == 1 ? 0xc0 : 0xc1);
        emit(1); /* lock xadd returns the old value in the accumulator */
        narrow(t);
        return t;
    }
    if (operation == 2 || operation == 5) {
        long order = atomic_order();
        if (operation == 2 && order != 0 && order != 3 && order != 5) diagnostic("invalid store order");
        need(')');
        if (operation == 5 || order == 5) {
            emit(0x59); /* pop rcx */
            --stacked;
            atomic_width(bytes);
            pair(bytes == 1 ? 0x86 : 0x87, 1); /* xchg [rcx], accumulator */
            if (operation == 5) {
                narrow(t == 10 ? 5 : t);
                return t;
            }
        } else store_at(t);
        return 4;
    }

    /* A strong operation is valid for both forms. Evaluate weak for
     * side effects and preserve the desired value across that expression. */
    push_value();
    operand(expression(1));
    need(',');
    long success = atomic_order();
    need(',');
    long failure = atomic_order();
    if (failure == 3 || failure == 4 || failure > success || (success == 3 && failure))
        diagnostic("invalid compare failure order");
    need(')');
    pair(0x5a, 0x59); /* pop rdx, pop rcx */
    emit(0x5f);       /* pop rdi */
    stacked -= 3;
    atomic_width(bytes);
    pair(bytes == 1 ? 0x8a : 0x8b, 1); /* load expected */
    emit(0xf0);
    atomic_width(bytes);
    pair(0x0f, bytes == 1 ? 0xb0 : 0xb1);
    emit(0x17); /* lock cmpxchg [rdi], desired */
    pair(0x74, bytes == 8 || bytes == 2 ? 3 : 2);
    atomic_width(bytes);
    pair(bytes == 1 ? 0x88 : 0x89, 1); /* failure writes the observed value back to expected */
    compare_result(0x94); /* mov did not change ZF */
    return 10;
}

long primary(void) {
    array_bytes = 0;
    if (tok == 256) {
        long n = number_value;
        long number_type = integer_type;
        advance();
        constant(n);
        return number_type;
    }
    if (tok == 257) {
        wide(0x8d, 5);
        reference(1, number_value);
        array_bytes = literal_size - number_value;
        advance();
        return 257;
    }
    if (take('(')) {
        if (type_start()) {
            long cast_to = parse_type();
            need(')');
            if (aggregate(cast_to) && tok == '{') {
                long offset = reserve_local(cast_to, 0);
                initialize_record(cast_to, -offset, 0);
                local_address(offset);
                array_bytes = 0;
                return -cast_to;
            }
            long cast_from = expression(12);
            if (cast_to != 4) operand(cast_from);
            array_bytes = 0;
            narrow(cast_to);
            return cast_to;
        }
        long grouped = expression(1);
        need(')');
        return grouped;
    }
    if (keyword("offsetof")) {
        constant(member_offset());
        array_bytes = 0;
        return 7;
    }
    if (keyword("_Alignof")) {
        constant(type_alignment());
        return 7;
    }
    if (keyword("sizeof")) {
        constant(object_size());
        array_bytes = 0;
        return 7;
    }
    long id = name_token();
    long i = lookup(id);
    if (!i && global_type[id] <= 0 && take('(')) {
        long bits32 = !strcmp(spelling[id], "__builtin_ctz") || !strcmp(spelling[id], "__builtin_clz");
        long leading = !strcmp(spelling[id], "__builtin_clzll") || !strcmp(spelling[id], "__builtin_clz");
        if (bits32 || leading || !strcmp(spelling[id], "__builtin_ctzll")) {
            if (operand(expression(1)) >= 256) diagnostic("expected integer for bit scan");
            need(')');
            /* The C builtins require nonzero input. Baseline AMD64 has
             * BSF/BSR, so these do not depend on BMI1 or LZCNT. */
            if (!bits32) emit(0x48);
            pair(0x0f, leading ? 0xbd : 0xbc);
            emit(0xc0);
            if (leading) {
                pair(0x83, 0xf0);
                emit(bits32 ? 31 : 63);
            }
            array_bytes = 0;
            return 2;
        }
        if (!strcmp(spelling[id], "__atomic_thread_fence")) {
            long order = atomic_order();
            need(')');
            /* Keep even the weaker fences explicit at device queue boundaries.
             * Relaxed needs no instruction. */
            if (order) {
                pair(0x0f, 0xae);
                emit(order <= 2 ? 0xe8 : order == 3 ? 0xf8 : 0xf0);
            }
            return 4;
        }
        long operation = 0;
        if (!strcmp(spelling[id], "__atomic_load_n")) operation = 1;
        if (!strcmp(spelling[id], "__atomic_store_n")) operation = 2;
        if (!strcmp(spelling[id], "__atomic_compare_exchange_n")) operation = 3;
        if (!strcmp(spelling[id], "__atomic_fetch_add")) operation = 4;
        if (!strcmp(spelling[id], "__atomic_exchange_n")) operation = 5;
        if (!strcmp(spelling[id], "__atomic_fetch_sub")) operation = 6;
        if (!strcmp(spelling[id], "__atomic_fetch_or")) operation = 7;
        if (operation) {
            long atomic_type = atomic_builtin(operation);
            array_bytes = 0;
            return atomic_type;
        }
        if (!strcmp(spelling[id], "__builtin_trap")) {
            need(')');
            pair(0x0f, 0x0b);
            return 4;
        }
        long result = function_call(id, 0);
        array_bytes = 0;
        return result;
    }
    if (i) {
        if (local_storage[i] == LOCAL_ENUM) {
            constant(local_slot[i]);
            return 2;
        }
        if (local_storage[i] == LOCAL_LITERAL) {
            wide(0x8d, 5);
            reference(1, local_slot[i]);
        } else if (local_storage[i] == LOCAL_STATIC) {
            wide(0x8d, 5);
            reference(5, local_slot[i]);
        } else local_address(local_slot[i]);
        if (local_array[i]) {
            array_bytes = width(local_type[i]) * local_array[i];
            return local_type[i] + 256;
        }
        return -local_type[i];
    }
    if (enumerator[id]) {
        constant(enum_value[id]);
        return 2;
    }
    if (global_type[id] < 0) {
        wide(0x8d, 5);
        reference(3, id);
        return callback_type(-global_type[id], arity[id], signature + PARAM_LIMIT * id);
    }
    if (!global_type[id]) diagnostic("unknown variable");
    if (tls_value[id]) {
        /* mov rax, [fs:0] followed by add rax, symbol@tpoff */
        emit(0x64);
        wide(0x8b, 4);
        emit(0x25);
        displacement(0);
        pair(0x48, 5);
        reference(7, id);
    } else {
        wide(0x8d, 5);
        reference(5, id);
    }
    if (array_value[id]) {
        array_bytes = width(global_type[id]) * array_value[id];
        return global_type[id] + 256;
    }
    return -global_type[id];
}

/* Each subscript removes one dimension. The row decays to a pointer
 * except when sizeof needs its full byte count. */
long indirect_type(long pointer) {
    long t = pointer - 256;
    if (array_row(t)) {
        array_bytes = width(t);
        return row_base[t - 4096] + 256;
    }
    array_bytes = 0;
    return -t;
}

long unary(void) {
    long op = tok;
    if (op == '+' * 257 || op == '-' * 257) {
        advance();
        return update_value(expression(12), op, 0);
    }
    if (op == '&' || op == '*' || op == '-' || op == '!' || op == '~' || op == '+') {
        advance();
        long t = expression(12);
        long bytes = array_bytes;
        array_bytes = 0;
        if (op == '&') {
            if (bytes > 0 && t >= 256) return row_type(t - 256, bytes / width(t - 256)) + 256;
            if (t >= 0) diagnostic("address requires an object");
            return 256 - t;
        }
        t = operand(t);
        if (op == '*') {
            if (callback(t)) return t;
            if (t < 256 || t == 260) diagnostic("invalid dereference");
            return indirect_type(t);
        }
        if (op == '!') {
            wide(0x85, 0xc0);
            compare_result(0x94);
            return 2;
        }
        if (t >= 256) diagnostic("invalid pointer operation");
        if (op == '-') wide(0xf7, 0xd8);
        if (op == '~') wide(0xf7, 0xd0);
        t = integer_rank(t);
        narrow(t);
        return t;
    }
    long result = primary();
    while (1) {
        if (take('(')) {
            result = function_call(0, operand(result));
            array_bytes = 0;
            continue;
        }
        if (tok == '+' * 257 || tok == '-' * 257) {
            long operation = tok;
            advance();
            return update_value(result, operation, 1);
        }
        if (tok == '.' || tok == '-' + '>' * 256) {
            long temporary = tok == '.' && aggregate(result);
            long owner = temporary ? result : -result;
            if (tok != '.') owner = operand(result) - 256;
            if (!aggregate(owner)) diagnostic("struct expected");
            advance();
            long item = member(owner, name_token());
            if (!item) diagnostic("unknown member");
            pair(0x48, 5);
            displacement(field_offset[item]);
            result = -field_type[item];
            array_bytes = width(field_type[item]) * field_array[item];
            if (field_array[item]) result = field_type[item] + 256;
            else if (temporary) {
                if (aggregate(-result)) result = -result;
                else result = value(result);
            }
            continue;
        }
        if (!take('[')) break;
        long pointer = operand(result);
        if (pointer < 256 || callback(pointer)) diagnostic("index requires pointer");
        push_value();
        if (operand(expression(1)) >= 256) diagnostic("integer index expected");
        need(']');
        scale_index(width(pointer - 256));
        pop_left();
        wide(1, 0xc8);
        result = indirect_type(pointer);
    }
    return result;
}

long precedence(long op) {
    if (op / 65536 == '=') return 1;
    if (op == '=' || (op / 256 == '=' && op % 256 != '=' && op % 256 != '!' &&
        op % 256 != '<' && op % 256 != '>')) return 1;
    if (op == '|' * 257) return 2;
    if (op == '&' * 257) return 3;
    if (op == '|') return 4;
    if (op == '^') return 5;
    if (op == '&') return 6;
    if (op == '=' * 257 || op == '!' + '=' * 256) return 7;
    if (op == '<' || op == '>' || op == '<' + '=' * 256 || op == '>' + '=' * 256) return 8;
    if (op == '<' * 257 || op == '>' * 257) return 9;
    if (op == '+' || op == '-') return 10;
    if (op == '*' || op == '/' || op == '%') return 11;
    return 0;
}

long binary(long op, long lhs, long rhs) {
    long result = common_type(lhs, rhs);
    if (precedence(op) == 9) result = integer_rank(lhs);
    long uns = result == 6 || result == 7 || result >= 256;
    if (result == 6 && precedence(op) != 9) narrow(6);
    if (precedence(op) == 7 || precedence(op) == 8) {
        pop_left();
        if (result == 6) narrow(6);
        wide(0x39, 0xc8);
        if (op == '=' * 257) compare_result(0x94);
        if (op == '!' + '=' * 256) compare_result(0x95);
        /* Unsigned comparisons use B/A/BE/AE, signed ones L/G/LE/GE. */
        if (op == '<') compare_result(uns ? 0x92 : 0x9c);
        if (op == '>') compare_result(uns ? 0x97 : 0x9f);
        if (op == '<' + '=' * 256) compare_result(uns ? 0x96 : 0x9e);
        if (op == '>' + '=' * 256) compare_result(uns ? 0x93 : 0x9d);
        return 2;
    }
    if (callback(lhs) || callback(rhs)) diagnostic("invalid callback arithmetic");
    if (op == '-' && lhs >= 256 && rhs >= 256) {
        if (lhs != rhs) diagnostic("incompatible pointer difference");
        long stride = width(lhs - 256);
        pop_left();
        wide(0x29, 0xc8);
        if (stride > 1) {
            emit(0xb9);
            displacement(stride);
            pair(0x48, 0x99);
            wide(0xf7, 0xf9);
        }
        return 3;
    }
    if (lhs >= 256 || rhs >= 256) {
        if (lhs < 256 || rhs >= 256 || (op != '+' && op != '-')) diagnostic("invalid pointer arithmetic");
        scale_index(width(lhs - 256));
        result = lhs;
    }
    pop_left();
    if (result == 6) narrow(6);
    if (op == '+') wide(1, 0xc8);
    else if (op == '-') wide(0x29, 0xc8);
    else if (op == '*') {
        wide(0x0f, 0xaf);
        emit(0xc1);
    } else if (op == '/' || op == '%') {
        if (uns) {
            pair(0x31, 0xd2);
            wide(0xf7, 0xf1);
        } else {
            pair(0x48, 0x99);
            wide(0xf7, 0xf9);
        }
        if (op == '%') wide(0x89, 0xd0);
    } else if (op == '|') wide(9, 0xc8);
    else if (op == '&') wide(0x21, 0xc8);
    else if (op == '^') wide(0x31, 0xc8);
    else if (op == '<' * 257) wide(0xd3, 0xe0);
    else if (op == '>' * 257) wide(0xd3, uns ? 0xe8 : 0xf8);
    else diagnostic("unknown operation");
    narrow(result);
    return result;
}

void descend(void) {
    depth = depth + 1;
    if (depth > 56) diagnostic("nesting limit");
}

/* An aggregate result is already represented by its address. Select
 * the address from the live branch and expose it as a non-lvalue. */
long conditional_value(long t) {
    if (aggregate(-t)) return -t;
    if (aggregate(t)) return t;
    return operand(t);
}

/* Pratt parser with lazy conversion of lvalues. The right side of
 * assignment may itself be an assignment. Only one arm of && or ||
 * executes when the left operand determines the result. */
long expression(long priority) {
    descend();
    long t = unary();
    while (precedence(tok) >= priority || (tok == '?' && priority <= 2)) {
        if (take('?')) {
            operand(t);
            long alternate = branch(0);
            long yes = conditional_value(expression(1));
            need(':');
            long finish = jump();
            bind(alternate, pc);
            long no = conditional_value(expression(2));
            bind(finish, pc);
            array_bytes = 0;
            if (aggregate(yes) || aggregate(no)) {
                if (yes != no) diagnostic("incompatible conditional records");
                t = yes;
            } else {
                t = common_type(yes, no);
                narrow(t);
            }
            continue;
        }
        long op = tok;
        long level = precedence(op);
        advance();
        if (level == 1) {
            if (t >= 0) diagnostic("assignment requires an object");
            push_value();
            if (op == '=') assign_value(-t, expression(level));
            else {
                long lhs = operand(t);
                push_value();
                long right = operand(expression(level));
                binary(op % (op > 65535 ? 65536 : 256), lhs, right);
                store_at(-t);
            }
            t = -t;
        } else if (level == 2 || level == 3) {
            operand(t);
            long skip = branch(level == 2);
            operand(expression(level + 1));
            bind(skip, pc);
            wide(0x85, 0xc0);
            compare_result(0x95);
            t = 2;
        } else {
            t = operand(t);
            push_value();
            long rhs = operand(expression(level + 1));
            t = binary(op, t, rhs);
        }
        array_bytes = 0;
    }
    depth = depth - 1;
    return t;
}
