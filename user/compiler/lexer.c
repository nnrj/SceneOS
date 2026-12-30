/* SceneOS native C compiler. The entry at /share/cc.c includes the
 * original files from /share/compiler in one translation unit.
 * No generated assembler, host libraries or host callbacks. */

char source[262146];
int source_line[262146];
char system_source[262146];
long integer_type;
long cursor;
long line_no;
long tok;
long number_value;
long identifier;
long token_start;
long token_length;
char *spelling[4096];
long source_file;
char *link_input;

void diagnostic(char *reason) {
    char digits[20];
    long end = 20;
    long n = line_no;
    while (n) {
        end = end - 1;
        digits[end] = (char)('0' + n % 10);
        n = n / 10;
    }
    write_all(2, "cc ", 3);
    if (link_input) write_all(2, link_input, strlen(link_input));
    else {
        if (source_file) {
            write_all(2, spelling[source_file], strlen(spelling[source_file]));
            write_all(2, ":", 1);
        }
        write_all(2, digits + end, (size_t)(20 - end));
    }
    write_all(2, "  ", 2);
    write_all(2, reason, strlen(reason));
    write_all(2, "\n", 1);
    _Exit(2);
}

long digit(long c) {
    return c >= '0' && c <= '9';
}

long letter(long c) {
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

long hex_value(long c) {
    if (digit(c)) return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 16;
}

/* Intern identifiers once. Index zero denotes a miss. */
char names[131072];
long names_size;
long first_name[2048];
long next_name[4096];
long name_count;
long intern(char *s, long n) {
    long i = 0;
    long h = 0;
    while (i < n) {
        h = (h * 33 + s[i]) & 2047;
        i = i + 1;
    }
    i = first_name[h];
    while (i) {
        if ((long)strlen(spelling[i]) == n && !memcmp(s, spelling[i], (size_t)n)) return i;
        i = next_name[i];
    }
    if (name_count >= 4095 || names_size + n + 1 > 131072) diagnostic("too many names");
    name_count = name_count + 1;
    i = name_count;
    next_name[i] = first_name[h];
    first_name[h] = i;
    spelling[i] = names + names_size;
    memcpy(spelling[i], s, (size_t)n);
    names_size = names_size + n + 1;
    return i;
}

long escaped(void) {
    long c = source[cursor];
    if (!c || c == '\n' || c == '\r') diagnostic("unterminated literal");
    cursor = cursor + 1;
    if (c != '\\') return c;
    c = source[cursor];
    cursor = cursor + 1;
    if (c == 'n') return '\n';
    if (c == 'r') return '\r';
    if (c == 't') return '\t';
    if (c == 'b') return '\b';
    if (c == '0') return 0;
    if (c == '\\' || c == '"' || c == '\'') return c;
    if (c == 'x') {
        long a = hex_value(source[cursor]);
        long b = hex_value(source[cursor + 1]);
        if (a > 15 || b > 15) diagnostic("expected two hex digits");
        cursor = cursor + 2;
        return a * 16 + b;
    }
    diagnostic("unknown escape");
    return 0;
}

char literal[131072];
long literal_size;
void literal_byte(long value) {
    if (literal_size == 131072) diagnostic("literal pool full");
    literal[literal_size] = (char)value;
    literal_size = literal_size + 1;
}

long skip_trivia(void) {
    long c = 0;
    while (1) {
        c = source[cursor];
        if (c == ' ' || c == '\r' || c == '\t' || c == '\n') {
            cursor = cursor + 1;
        } else if (c == '/' && source[cursor + 1] == '/') {
            while (source[cursor] && source[cursor] != '\n') cursor = cursor + 1;
        } else if (c == '/' && source[cursor + 1] == '*') {
            cursor = cursor + 2;
            while (source[cursor] != '*' || source[cursor + 1] != '/') {
                if (!source[cursor]) diagnostic("unterminated comment");
                if (source[cursor] == '\n') line_no = line_no + 1;
                cursor = cursor + 1;
            }
            cursor = cursor + 2;
        } else break;
    }
    return c;
}

/* Token 256 is an integer, 257 a string, 258 an identifier. Operators
 * pack up to three ASCII characters, least significant byte first. */
void advance(void) {
    long c = skip_trivia();
    if (c || cursor) {
        long location = source_line[c ? cursor : cursor - 1];
        line_no = location & 262143;
        source_file = location >> 18;
    }
    tok = c;
    token_start = cursor;
    if (!c) return;
    cursor = cursor + 1;
    long d = source[cursor];
    if (letter(c)) {
        while (letter(source[cursor]) || digit(source[cursor])) cursor = cursor + 1;
        token_length = cursor - token_start;
        identifier = intern(source + token_start, token_length);
        tok = 258;
    } else if (digit(c)) {
        uint64_t radix = 10;
        uint64_t bits = (uint64_t)(c - '0');
        if (c == '0' && (d == 'x' || d == 'X')) {
            cursor = cursor + 1;
            radix = 16;
            if (hex_value(source[cursor]) >= 16) diagnostic("expected hex digit");
        } else if (c == '0' && digit(d)) radix = 8;
        while ((uint64_t)hex_value(source[cursor]) < radix) {
            uint64_t x = (uint64_t)hex_value(source[cursor]);
            if (bits > ((uint64_t)-1 - x) / radix) diagnostic("integer overflow");
            bits = bits * radix + x;
            cursor = cursor + 1;
        }
        long suffix_u = source[cursor] == 'U' || source[cursor] == 'u';
        if (suffix_u) ++cursor;
        long suffix_l = source[cursor] == 'L' || source[cursor] == 'l';
        if (suffix_l) {
            /* LL and ll use the same signed/unsigned 64-bit types as L here. */
            long first = source[cursor++];
            if (source[cursor] == first) ++cursor;
        }
        if (suffix_l && !suffix_u && (source[cursor] == 'U' || source[cursor] == 'u')) {
            suffix_u = 1;
            ++cursor;
        }
        if (radix == 8 && digit(source[cursor])) diagnostic("invalid octal digit");
        if (bits > 9223372036854775807 && !suffix_u && radix == 10) diagnostic("integer overflow");
        if (suffix_u) integer_type = suffix_l || bits > 4294967295 ? 7 : 6;
        else if (!suffix_l && bits <= 2147483647) integer_type = 2;
        else if (!suffix_l && radix != 10 && bits <= 4294967295) integer_type = 6;
        else integer_type = bits > 9223372036854775807 ? 7 : 3;
        number_value = (long)bits;
        if (letter(source[cursor])) diagnostic("invalid integer suffix");
        tok = 256;
    } else if (c == '\'') {
        if (d == '\'') diagnostic("empty character");
        number_value = (char)escaped();
        integer_type = 2;
        if (source[cursor] != '\'') diagnostic("expected closing quote");
        cursor = cursor + 1;
        tok = 256;
    } else if (c == '"') {
        number_value = literal_size;
        /* Adjacent strings form one array, even across comments or lines. */
        do {
            while (source[cursor] != '"') literal_byte(escaped());
            ++cursor;
            if (skip_trivia() != '"') break;
            ++cursor;
        } while (1);
        literal_byte(0);
        tok = 257;
    } else if ((d == '=' && (c == '=' || c == '!' || c == '<' || c == '>' ||
        c == '+' || c == '-' || c == '/' || c == '*' || c == '%' || c == '&' || c == '|' || c == '^')) ||
        (c == '-' && d == '>') ||
               (d == c && (c == '&' || c == '|' || c == '<' || c == '>' || c == '+' || c == '-'))) {
        tok = c + d * 256;
        cursor = cursor + 1;
        if (c == d && (c == '<' || c == '>') && source[cursor] == '=') {
            tok += '=' * 65536;
            ++cursor;
        }
    } else if (c < 32 || c >= 127) diagnostic("invalid source byte");
}

long is_word(char *s) {
    return tok == 258 && !strcmp(spelling[identifier], s);
}

long take(long token) {
    if (tok != token) return 0;
    advance();
    return 1;
}

long keyword(char *s) {
    if (!is_word(s)) return 0;
    advance();
    return 1;
}

void need(long token) {
    if (!take(token)) diagnostic("unexpected token or missing delimiter");
}

long alias_type[4096];

long type_start(void) {
    return (tok == 258 && alias_type[identifier]) ||
        is_word("long") || is_word("int") || is_word("char") || is_word("void") ||
        is_word("const") || is_word("size_t") || is_word("unsigned") || is_word("struct") ||
        is_word("int64_t") || is_word("int32_t") || is_word("int16_t") || is_word("int8_t") ||
        is_word("uint64_t") || is_word("uint32_t") || is_word("uint16_t") || is_word("uint8_t") ||
        is_word("short") || is_word("uintptr_t") || is_word("_Bool") ||
        is_word("enum") || is_word("union") || is_word("volatile");
}

long name_token(void) {
    if (tok != 258 || type_start() || is_word("return") || is_word("if") ||
        is_word("else") || is_word("while") || is_word("for") || is_word("break") ||
        is_word("goto") || is_word("do") || is_word("static") || is_word("extern") ||
        is_word("_Thread_local") || is_word("_Static_assert") || is_word("_Noreturn") ||
        is_word("continue") || is_word("switch") || is_word("case") || is_word("default") ||
        is_word("typedef") || is_word("_Alignas") || is_word("_Alignof") || is_word("sizeof"))
        diagnostic("expected identifier");
    long id = identifier;
    advance();
    return id;
}
