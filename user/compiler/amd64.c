/* AMD64 code generator. Expressions produce RAX. Intermediate values
 * are stacked in evaluation order. Only caller-saved registers are used
 * outside the frame prologue and epilogue. */
char code[1048576];
long pc;
long stacked;
long frame;
long zero_size;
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

/* Pending PC-relative displacements are local to the output image.
 * 1 = literal, 2 = BSS, 3 = function, 4 = imported GOT slot. */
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

/* char=1, int=2, long=3, void=4. Add 8 per pointer level.
 * Negative types are addresses of modifiable objects. */
long width(long t) {
    if (t == 4) diagnostic("object of void type");
    if (t == 1) return 1;
    if (t == 2) return 4;
    return 8;
}

long parse_type(void) {
    long t = 0;
    if (keyword("char")) t = 1;
    else if (keyword("int")) t = 2;
    else if (keyword("long") || keyword("size_t")) t = 3;
    else if (keyword("void")) t = 4;
    else diagnostic("type expected");
    while (take('*')) {
        if (t >= 64) diagnostic("pointer too deep");
        t = t + 8;
    }
    return t;
}

void narrow(long t) {
    if (t == 1) {
        wide(0x0f, 0xbe);
        emit(0xc0);
    }
    if (t == 2) wide(0x63, 0xc0);
}

long value(long t) {
    if (t >= 0) return t;
    t = -t;
    if (t == 1) {
        wide(0x0f, 0xbe);
        emit(0);
    } else if (t == 2) wide(0x63, 0);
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
    if (t == 1) pair(0x88, 1);
    else if (t == 2) pair(0x89, 1);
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
        wide(0x6b, 0xc0);
        emit(size);
    }
}

/* Keep all entries for a function until their lexical scope ends.
 * Global names are indexed by intern ID. */
long global_type[4096];
long array_value[4096];
long address[4096];
long arity[4096];
long signature[24576];
long imported[4096];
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

/* These declarations use the signatures in scene-c@1. No host headers
 * are needed to build the compiler inside SceneOS. */
void runtime(char *name, long result, long args) {
    long id = intern(name, (long)strlen(name));
    global_type[id] = -result;
    arity[id] = args;
    defined[id] = 1;
    imported[id] = -1;
}

void builtins(void) {
    runtime("puts", 2, 1);
    runtime("_Exit", 4, 1);
    runtime("open", 2, 2);
    runtime("close", 2, 1);
    runtime("write", 3, 3);
    runtime("write_all", 2, 3);
    runtime("read", 3, 3);
    runtime("strlen", 3, 1);
    runtime("strcmp", 2, 2);
    runtime("memcmp", 2, 3);
    runtime("memcpy", 12, 3);
    runtime("memset", 12, 3);
    runtime("scene_call", 3, 5);
    runtime("scene_map", 12, 1);
    runtime("scene_unmap", 2, 1);
    runtime("getpid", 3, 0);
    runtime("getppid", 3, 0);
    runtime("publish", 2, 2);
    runtime("unlink", 2, 1);
    runtime("lseek", 3, 3);
    runtime("spawn", 3, 2);
    runtime("waitpid", 3, 2);
    runtime("fs_revision", 3, 0);
    runtime("fs_guarded", 2, 4);
}

long expression(long priority);

long function_call(long id) {
    long i = 0;
    if (global_type[id] >= 0 || lookup(id)) diagnostic("undeclared function");
    if (!take(')')) {
        while (1) {
            if (i >= arity[id]) diagnostic("extra argument");
            operand(expression(1));
            if (!imported[id]) narrow(signature[id * 6 + i]);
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
    if (imported[id]) {
        if (imported[id] < 0) {
            imports = imports + 1;
            import_id[imports] = id;
            imported[id] = imports;
        }
        pair(0xff, 0x15);
        reference(4, imported[id]);
    } else {
        emit(0xe8);
        reference(3, id);
    }
    if (stacked & 1) {
        wide(0x83, 0xc4);
        emit(8);
    }
    long t = -global_type[id];
    narrow(t);
    return t;
}
