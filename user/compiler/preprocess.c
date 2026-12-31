/* Translate directives before tokenization. Files are read under the
 * same volume revision as the root translation unit. Only declarations
 * from the read-only SDK may create dynamic imports. */
char raw[262144];
long raw_end;
long output_size;
long revision_id;
long definition[4096];
long replacement_end[4096];
long expanding[4096];
#define MACRO_LIMIT 12
int parameter_name[4096 * MACRO_LIMIT];
long parameter_count[4096];
long from_header;
long conditional_stack[32];
long conditional_depth;
long enabled;
long header_depth;
long freestanding;

void append_source(char c) {
    if (output_size >= 262144) diagnostic("expanded source too large");
    /* A file has at most 131072 physical lines. The upper 12 bits of
     * the location hold its interned path, or zero for assembly. */
    source_line[output_size] = (int)((source_file << 18) | line_no);
    system_source[output_size] = (char)from_header;
    source[output_size] = c;
    output_size = output_size + 1;
}

long blanks(long p, long end) {
    while (p < end && (raw[p] == ' ' || raw[p] == '\t' || raw[p] == '\r')) p = p + 1;
    return p;
}

long word_end(long p, long end) {
    if (p >= end || !letter(raw[p])) diagnostic("identifier expected in directive");
    p = p + 1;
    while (p < end && (letter(raw[p]) || digit(raw[p]))) p = p + 1;
    return p;
}

/* Negative definitions are the target's integer constant constructors.
 * Accept one unsuffixed decimal or hexadecimal token and attach the
 * platform suffix. The normal lexer validates value and range. */
long integer_macro(long p, long end, long bits) {
    p = blanks(p, end);
    if (p == end || raw[p] != '(') diagnostic("expected integer macro");
    p = blanks(p + 1, end);
    if (p == end || !digit(raw[p])) diagnostic("expected integer constant");
    append_source(' ');
    if (p + 1 < end && raw[p] == '0' && (raw[p + 1] == 'x' || raw[p + 1] == 'X')) {
        append_source(raw[p++]);
        append_source(raw[p++]);
        while (p < end && hex_value(raw[p]) < 16) append_source(raw[p++]);
    } else {
        while (p < end && digit(raw[p])) append_source(raw[p++]);
    }
    /* uint_least8_t and uint_least16_t promote to signed int on AMD64. */
    if (bits >= 32) append_source('U');
    if (bits == 64) append_source('L');
    append_source(' ');
    p = blanks(p, end);
    if (p == end || raw[p] != ')') diagnostic("invalid integer macro");
    return p + 1;
}

/* A macro may pass any of its parameters to another macro.
 * Keep each original argument span and the binding at the call site.
 * Only occurrences in the replacement list bind to the parameter. */
long binding_macro[25];
long binding_start[25 * MACRO_LIMIT];
long binding_end[25 * MACRO_LIMIT];
long binding_parent[25];

long parameter_index(long macro, long id) {
    for (long i = 0; i < parameter_count[macro]; ++i) {
        if (parameter_name[macro * MACRO_LIMIT + i] == id) return i;
    }
    return -1;
}

long argument_end(long p, long end) {
    long level = 0;
    long quote = 0;
    if (p == end || raw[p] == ')' || raw[p] == ',') diagnostic("missing macro argument");
    while (p < end) {
        long c = raw[p];
        if (quote) {
            if (c == '\\') ++p;
            else if (c == quote) quote = 0;
        } else if (c == '\'' || c == '"') quote = c;
        else if (c == '(') ++level;
        else if (c == ')') {
            if (!level) return p;
            --level;
        } else if (c == ',' && !level) return p;
        else if (c == '/' && p + 1 < end && (raw[p + 1] == '*' || raw[p + 1] == '/'))
            diagnostic("comment in macro argument");
        ++p;
    }
    diagnostic("unterminated macro argument");
    return end;
}

long comment;
/* A 128 KiB file can contain at most 65536 backslash-LF pairs.
 * Directives process any nested include before we begin the next line. */
int splice_at[65536];
long splice_count;
void expand(long p, long end, long depth_, long binding) {
    if (depth_ > 24) diagnostic("macro expansion limit");
    long splice = 0;
    while (p < end) {
        if (!depth_) {
            while (splice < splice_count && p >= splice_at[splice]) {
                ++line_no;
                ++splice;
            }
        }
        char c = raw[p];
        if (comment) {
            if (c == '*' && p + 1 < end && raw[p + 1] == '/') {
                comment = 0;
                p = p + 1;
            }
            p = p + 1;
        } else if (c == '/' && p + 1 < end && raw[p + 1] == '/') return;
        else if (c == '/' && p + 1 < end && raw[p + 1] == '*') {
            append_source(' ');
            p = p + 2;
            comment = 1;
        } else if (c == '"' || c == '\'') {
            append_source(c);
            p = p + 1;
            while (p < end && raw[p] != c) {
                if (raw[p] == '\\' && p + 1 < end) {
                    append_source(raw[p]);
                    p = p + 1;
                }
                append_source(raw[p]);
                p = p + 1;
            }
            if (p == end) diagnostic("unterminated literal");
            append_source(c);
            p = p + 1;
        } else if (letter(c) || digit(c)) {
            long a = p;
            p = p + 1;
            while (p < end && (letter(raw[p]) || digit(raw[p]))) p = p + 1;
            long id = 0;
            if (letter(c)) id = intern(raw + a, p - a);
            long call = blanks(p, end);
            long index = binding ? parameter_index(binding_macro[binding], id) : -1;
            if (index >= 0) {
                long outer = binding_macro[binding];
                long slot = binding * MACRO_LIMIT + index;
                expanding[outer] = 0;
                append_source(' ');
                expand(binding_start[slot], binding_end[slot], depth_ + 1, binding_parent[binding]);
                append_source(' ');
                expanding[outer] = 1;
            } else if (definition[id] < 0) p = integer_macro(p, end, -definition[id]);
            else if (definition[id] && (!parameter_count[id] || (call < end && raw[call] == '('))) {
                if (expanding[id]) diagnostic("recursive macro");
                long nested = 0;
                if (parameter_count[id]) {
                    if (depth_ >= 24) diagnostic("macro expansion limit");
                    nested = depth_ + 1;
                    binding_macro[nested] = id;
                    binding_parent[nested] = binding;
                    p = call + 1;
                    for (long i = 0; i < parameter_count[id]; ++i) {
                        long slot = nested * MACRO_LIMIT + i;
                        binding_start[slot] = blanks(p, end);
                        p = argument_end(binding_start[slot], end);
                        binding_end[slot] = p;
                        if (i + 1 == parameter_count[id]) {
                            if (raw[p] != ')') diagnostic("extra macro argument");
                        } else if (raw[p] != ',') diagnostic("missing macro argument");
                        ++p;
                    }
                }
                expanding[id] = 1;
                append_source(' ');
                expand(definition[id] - 1, replacement_end[id], depth_ + 1, nested);
                append_source(' ');
                expanding[id] = 0;
            } else {
                while (a < p) {
                    append_source(raw[a]);
                    a = a + 1;
                }
            }
        } else {
            append_source(c);
            p = p + 1;
        }
    }
}

void preprocess(char *path, long header);

/* Built-in target headers use the normal macro expansion path, including
 * #ifdef and #undef. Do not consume a file slot per primitive header. */
void target_macro(char *name, char *replacement) {
    long id = intern(name, (long)strlen(name));
    if (definition[id]) diagnostic("target macro already defined");
    if (!replacement) {
        if (!strcmp(name, "UINT8_C")) definition[id] = -8;
        else if (!strcmp(name, "UINT16_C")) definition[id] = -16;
        else definition[id] = !strcmp(name, "UINT32_C") ? -32 : -64;
        return;
    }
    long n = (long)strlen(replacement);
    if (n >= 262144 - raw_end) diagnostic("input budget exceeded");
    definition[id] = raw_end + 1;
    memcpy(raw + raw_end, replacement, (size_t)n);
    raw_end += n;
    replacement_end[id] = raw_end;
}

long stdbool_seen;
long stdint_seen;

void include_file(long p, long end) {
    long local_header = p < end && raw[p] == '"';
    if (p >= end || (!local_header && raw[p] != '<')) diagnostic("expected SDK include");
    long closer = local_header ? '"' : '>';
    long a = p + 1;
    long parents = 0;
    if (local_header && freestanding) {
        while (a + 2 < end && !memcmp(raw + a, "../", 3)) {
            ++parents;
            a += 3;
        }
    }
    p = a;
    while (p < end && raw[p] != closer) {
        char c = raw[p];
        if (!(letter(c) || digit(c) || c == '.' || c == '/') ||
            (c == '/' && (p == a || raw[p - 1] == '/')) ||
            (c == '.' && p + 1 < end && raw[p + 1] == '.') ||
            (c == '.' && (p == a || raw[p - 1] == '/') && (p + 1 == end ||
                raw[p + 1] == '/' || raw[p + 1] == closer))) diagnostic("invalid include path");
        p = p + 1;
    }
    if (p == end || p == a || p - a + 3 * parents > 96 || blanks(p + 1, end) != end)
        diagnostic("invalid include");
    if (raw[p - 1] == '/') diagnostic("invalid include path");
    if (local_header) {
        /* Only the read-only SDK source tree permits a leading parent
         * chain. Resolve it here, never pass traversal components to VFS.
         * Private headers cannot grant runtime imports. */
        char sibling[SCENE_PATH_CAP];
        char *current_file = spelling[source_file];
        long n = (long)strlen(current_file);
        while (n && current_file[n - 1] != '/') --n;
        if (parents) {
            long root = (long)sizeof("/share/sdk/src/") - 1;
            if (n < root || memcmp(current_file, "/share/sdk/src/", (size_t)root))
                diagnostic("invalid include path");
            for (long i = root; i < n; ++i) {
                if (current_file[i - 1] == '/' && (current_file[i] == '/' || current_file[i] == '.'))
                    diagnostic("invalid include path");
            }
            while (parents) {
                if (n <= root) diagnostic("invalid include path");
                --n;
                while (current_file[n - 1] != '/') --n;
                --parents;
            }
        }
        if (n + p - a >= SCENE_PATH_CAP) diagnostic("long local header path");
        memcpy(sibling, current_file, (size_t)n);
        memcpy(sibling + n, raw + a, (size_t)(p - a));
        sibling[n + p - a] = 0;
        preprocess(sibling, 0);
        return;
    }
    char path[128];
    memcpy(path, "/share/sdk/include/", 19);
    memcpy(path + 19, raw + a, (size_t)(p - a));
    path[19 + p - a] = 0;
    if (!strcmp(path + 19, "stddef.h")) return;
    if (!strcmp(path + 19, "stdbool.h")) {
        if (!stdbool_seen) {
            target_macro("bool", "_Bool");
            target_macro("false", "0");
            target_macro("true", "1");
            stdbool_seen = 1;
        }
        return;
    }
    if (!strcmp(path + 19, "stdint.h")) {
        if (!stdint_seen) {
            target_macro("UINT8_C", 0);
            target_macro("UINT16_C", 0);
            target_macro("UINT32_C", 0);
            target_macro("UINT64_C", 0);
            target_macro("UINT64_MAX", "18446744073709551615UL");
            target_macro("UINTPTR_MAX", "18446744073709551615UL");
            target_macro("SIZE_MAX", "18446744073709551615UL");
            target_macro("UINT32_MAX", "4294967295U");
            target_macro("INT32_MIN", "(-2147483647-1)");
            target_macro("INT32_MAX", "2147483647");
            target_macro("UINT16_MAX", "65535");
            target_macro("UINT8_MAX", "255");
            target_macro("INT16_MIN", "(-32767-1)");
            target_macro("INT16_MAX", "32767");
            target_macro("INT64_MAX", "9223372036854775807L");
            stdint_seen = 1;
        }
        return;
    }
    if (freestanding) {
        char kernel_path[128];
        memcpy(kernel_path, "/share/sdk/kernel/include/", 26);
        memcpy(kernel_path + 26, path + 19, (size_t)(p - a + 1));
        struct scene_stat st;
        if (!stat(kernel_path, &st)) {
            preprocess(kernel_path, 0);
            return;
        }
    }
    preprocess(path, !freestanding);
}

/* Parse a disjunction of conjunctions. Parse every operand for syntax
 * even if the truth value is known within a selected condition. */
long defined_condition(long p, long end) {
    long result = 0;
    long term = 1;
    while (1) {
        long invert = p < end && raw[p] == '!';
        if (invert) p = blanks(p + 1, end);
        long q = word_end(p, end);
        if (strcmp(spelling[intern(raw + p, q - p)], "defined")) diagnostic("expected defined");
        p = blanks(q, end);
        long grouped = p < end && raw[p] == '(';
        if (grouped) p = blanks(p + 1, end);
        q = word_end(p, end);
        long present = definition[intern(raw + p, q - p)] != 0;
        term = term && present != invert;
        p = blanks(q, end);
        if (grouped) {
            if (p == end || raw[p] != ')') diagnostic("missing closing parenthesis");
            p = blanks(p + 1, end);
        }
        if (p == end) return result || term;
        if (p + 1 >= end || raw[p + 1] != raw[p] || (raw[p] != '&' && raw[p] != '|'))
            diagnostic("extra conditional tokens");
        if (raw[p] == '|') {
            result = result || term;
            term = 1;
        }
        p = blanks(p + 2, end);
    }
}

void directive(long p, long end, long base) {
    long a = blanks(p, end);
    long q = word_end(a, end);
    char *kind = spelling[intern(raw + a, q - a)];
    p = blanks(q, end);
    if (!strcmp(kind, "endif") || !strcmp(kind, "else")) {
        if (base == conditional_depth || p != end) diagnostic("unmatched conditional");
        long parent = conditional_stack[conditional_depth - 1];
        if (!strcmp(kind, "endif")) {
            conditional_depth = conditional_depth - 1;
            enabled = parent & 1;
        } else {
            if (parent & 2) diagnostic("duplicate else");
            conditional_stack[conditional_depth - 1] = parent | 2;
            enabled = (parent & 1) && !(parent & 4);
        }
        return;
    }
    long alternative = !strcmp(kind, "elif");
    if (alternative || !strcmp(kind, "ifdef") || !strcmp(kind, "ifndef") || !strcmp(kind, "if")) {
        /* bit 0: active parent, bit 1: final else, bit 2: branch selected */
        if (alternative) {
            if (base == conditional_depth) diagnostic("unmatched conditional");
            if (conditional_stack[conditional_depth - 1] & 2) diagnostic("elif after else");
        } else {
            if (conditional_depth == 32) diagnostic("conditional depth limit");
            conditional_stack[conditional_depth++] = enabled;
        }
        /* Keep tracking directives inside skipped groups, but their tokens
         * may use condition syntax specific to another target. */
        long state = conditional_stack[conditional_depth - 1];
        if (!(state & 1) || (state & 4)) {
            enabled = 0;
            return;
        }
        long selected = 0;
        if (alternative || !strcmp(kind, "if")) selected = defined_condition(p, end);
        else {
            q = word_end(p, end);
            if (blanks(q, end) != end) diagnostic("extra conditional tokens");
            long present = definition[intern(raw + p, q - p)] != 0;
            selected = present != !strcmp(kind, "ifndef");
        }
        enabled = selected;
        if (enabled) conditional_stack[conditional_depth - 1] |= 4;
        return;
    }
    if (!enabled) return;
    if (!strcmp(kind, "include")) {
        include_file(p, end);
        return;
    }
    if (!strcmp(kind, "define") || !strcmp(kind, "undef")) {
        q = word_end(p, end);
        long id = intern(raw + p, q - p);
        if (!strcmp(kind, "undef")) {
            definition[id] = 0;
            parameter_count[id] = 0;
        } else {
            if (definition[id]) diagnostic("macro already defined");
            if (q < end && raw[q] == '(') {
                do {
                    long start = blanks(q + 1, end);
                    q = word_end(start, end);
                    long name = intern(raw + start, q - start);
                    if (parameter_count[id] == MACRO_LIMIT) diagnostic("too many macro parameters");
                    if (parameter_index(id, name) >= 0) diagnostic("duplicate macro parameter");
                    parameter_name[id * MACRO_LIMIT + parameter_count[id]++] = (int)name;
                    q = blanks(q, end);
                    if (q == end || (raw[q] != ',' && raw[q] != ')')) diagnostic("expected macro delimiter");
                } while (raw[q] == ',');
                ++q;
            }
            definition[id] = blanks(q, end) + 1;
            replacement_end[id] = end;
        }
        return;
    }
    diagnostic("unsupported directive");
}

void read_source(char *path) {
    int fd = fs_guarded(revision_id, 12, path, 128);
    if (fd < 0) diagnostic("cannot open source or header");
    long p = raw_end;
    while (1) {
        if (raw_end == 262144) diagnostic("input budget exceeded");
        long n = read(fd, raw + raw_end, (size_t)(262144 - raw_end));
        if (n < 0) diagnostic("source read failed");
        if (!n) break;
        raw_end = raw_end + n;
        if (raw_end - p > 131072) diagnostic("source exceeds 128 KiB");
    }
    if (close(fd)) diagnostic("source close failed");
}

void preprocess(char *path, long header) {
    if (header_depth >= 12) diagnostic("include depth limit");
    long base = conditional_depth;
    long saved = line_no;
    long old_origin = from_header;
    long previous = source_file;
    source_file = intern(path, (long)strlen(path));
    from_header = header;
    line_no = 1;
    header_depth = header_depth + 1;
    long p = raw_end;
    read_source(path);
    long end = raw_end;
    while (p < end) {
        /* Compact just this logical line in place. Keep the raw byte
         * budget, macro spans and offsets of later lines unchanged. */
        long q = p;
        long next = p;
        long physical = line_no;
        splice_count = 0;
        while (next < end) {
            char c = raw[next++];
            if (c == '\n') break;
            if (!c) {
                line_no = physical;
                diagnostic("zero byte in source");
            }
            if (c == '\\') {
                long eol = next;
                if (eol < end && raw[eol] == '\r') ++eol;
                if (eol < end && raw[eol] == '\n') {
                    next = eol + 1;
                    splice_at[splice_count++] = (int)q;
                    ++physical;
                    continue;
                }
            }
            raw[q++] = c;
        }
        long start = blanks(p, q);
        if (!comment && start < q && raw[start] == '#') directive(start + 1, q, base);
        else if (enabled) expand(p, q, 0, 0);
        append_source('\n');
        p = next;
        line_no = physical + 1;
    }
    if (conditional_depth != base) diagnostic("unterminated conditional");
    if (comment) diagnostic("unterminated comment");
    from_header = old_origin;
    source_file = previous;
    header_depth = header_depth - 1;
    line_no = saved;
}

void input(char *path, long revision) {
    revision_id = revision;
    enabled = 1;
    target_macro("__x86_64__", "1");
    target_macro("__ATOMIC_RELAXED", "0");
    target_macro("__ATOMIC_CONSUME", "1");
    target_macro("__ATOMIC_ACQUIRE", "2");
    target_macro("__ATOMIC_RELEASE", "3");
    target_macro("__ATOMIC_ACQ_REL", "4");
    target_macro("__ATOMIC_SEQ_CST", "5");
    if (!freestanding) {
        preprocess("/share/sdk/include/scene.h", 1);
        preprocess("/share/sdk/include/string.h", 1);
    }
    if (path) preprocess(path, 0);
    else preprocess("/share/sdk/include/errno.h", 1);
}
