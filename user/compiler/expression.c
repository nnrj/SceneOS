long primary(void) {
    if (tok == 256) {
        long n = number_value;
        advance();
        constant(n);
        if (n <= 2147483647) return 2;
        return 3;
    }
    if (tok == 257) {
        wide(0x8d, 5);
        reference(1, number_value);
        advance();
        return 9;
    }
    if (take('(')) {
        if (type_start()) {
            long cast_to = parse_type();
            need(')');
            operand(expression(12));
            narrow(cast_to);
            return cast_to;
        }
        long grouped = expression(1);
        need(')');
        return grouped;
    }
    if (keyword("sizeof")) {
        need('(');
        long size = width(parse_type());
        need(')');
        constant(size);
        return 3;
    }
    long id = name_token();
    if (take('(')) return function_call(id);
    long i = lookup(id);
    if (i) {
        local_address(local_slot[i]);
        if (local_array[i]) return local_type[i] + 8;
        return -local_type[i];
    }
    if (global_type[id] <= 0) diagnostic("unknown variable");
    wide(0x8d, 5);
    reference(2, address[id]);
    if (array_value[id]) return global_type[id] + 8;
    return -global_type[id];
}

long unary(void) {
    long op = tok;
    if (op == '&' || op == '*' || op == '-' || op == '!' || op == '~' || op == '+') {
        advance();
        long t = expression(12);
        if (op == '&') {
            if (t >= 0) diagnostic("address requires an object");
            return 8 - t;
        }
        t = operand(t);
        if (op == '*') {
            if (t < 8 || t == 12) diagnostic("invalid dereference");
            return 8 - t;
        }
        if (op == '!') {
            wide(0x85, 0xc0);
            compare_result(0x94);
            return 2;
        }
        if (t >= 8) diagnostic("invalid pointer operation");
        if (op == '-') wide(0xf7, 0xd8);
        if (op == '~') wide(0xf7, 0xd0);
        if (t == 1) t = 2;
        narrow(t);
        return t;
    }
    long result = primary();
    while (take('[')) {
        long pointer = operand(result);
        if (pointer < 8) diagnostic("index requires pointer");
        push_value();
        if (operand(expression(1)) >= 8) diagnostic("integer index expected");
        need(']');
        scale_index(width(pointer - 8));
        pop_left();
        wide(1, 0xc8);
        result = 8 - pointer;
    }
    return result;
}

long precedence(long op) {
    if (op == '=') return 1;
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
    long result = 2;
    if (lhs == 3 || rhs == 3) result = 3;
    if (precedence(op) == 7 || precedence(op) == 8) {
        pop_left();
        wide(0x39, 0xc8);
        if (op == '=' * 257) compare_result(0x94);
        if (op == '!' + '=' * 256) compare_result(0x95);
        if (op == '<') compare_result(0x9c);
        if (op == '>') compare_result(0x9f);
        if (op == '<' + '=' * 256) compare_result(0x9e);
        if (op == '>' + '=' * 256) compare_result(0x9d);
        return 2;
    }
    if (lhs >= 8 || rhs >= 8) {
        if (lhs < 8 || rhs >= 8 || (op != '+' && op != '-')) diagnostic("invalid pointer arithmetic");
        scale_index(width(lhs - 8));
        result = lhs;
    }
    pop_left();
    if (op == '+') wide(1, 0xc8);
    else if (op == '-') wide(0x29, 0xc8);
    else if (op == '*') {
        wide(0x0f, 0xaf);
        emit(0xc1);
    } else if (op == '/' || op == '%') {
        pair(0x48, 0x99);
        wide(0xf7, 0xf9);
        if (op == '%') wide(0x89, 0xd0);
    } else if (op == '|') wide(9, 0xc8);
    else if (op == '&') wide(0x21, 0xc8);
    else if (op == '^') wide(0x31, 0xc8);
    else if (op == '<' * 257) wide(0xd3, 0xe0);
    else if (op == '>' * 257) wide(0xd3, 0xf8);
    else diagnostic("unknown operation");
    if (precedence(op) == 9 && lhs != 3) result = 2;
    narrow(result);
    return result;
}

void descend(void) {
    depth = depth + 1;
    if (depth > 56) diagnostic("nesting limit");
}

/* Pratt parser with lazy conversion of lvalues. The right side of
 * assignment may itself be an assignment. Only one arm of && or ||
 * executes when the left operand determines the result. */
long expression(long priority) {
    descend();
    long t = unary();
    while (precedence(tok) >= priority) {
        long op = tok;
        long level = precedence(op);
        advance();
        if (level == 1) {
            if (t >= 0) diagnostic("assignment requires an object");
            push_value();
            operand(expression(level));
            t = -t;
            store_at(t);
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
    }
    depth = depth - 1;
    return t;
}
