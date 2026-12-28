#include <scene.h>
#include <string.h>

#define SCALE 1000000U
#define LIMIT 1000000000.0

static void skip(const char **p) {
    while (**p == ' ' || **p == '\t') {
        ++*p;
    }
}

static int decimal(const char **p, double *out) {
    uint64_t mantissa = 0;
    uint64_t divisor = 1;
    unsigned digits = 0;
    int point = 0;
    while ((**p >= '0' && **p <= '9') || (**p == '.' && !point)) {
        if (**p == '.') {
            point = 1;
        } else {
            if (++digits > 15U) {
                return 0;
            }
            mantissa = mantissa * 10U + (unsigned)(**p - '0');
            if (point) {
                divisor *= 10U;
            }
        }
        ++*p;
    }
    *out = (double)mantissa / (double)divisor;
    return digits > 0 && *out <= LIMIT;
}

/* Precedence climbing. Bound recursion both for parentheses and for
 * right-hand operands. Equal precedence associates to the left. */
static int expression(const char **p, int min, unsigned depth, double *out) {
    if (depth > 32U) {
        return 0;
    }
    skip(p);
    const int negative = **p == '-';
    if (negative || **p == '+') {
        ++*p;
        skip(p);
    }
    double value;
    if (**p == '(') {
        ++*p;
        if (!expression(p, 1, depth + 1U, &value) || **p != ')') {
            return 0;
        }
        ++*p;
    } else if (!decimal(p, &value)) {
        return 0;
    }
    if (negative) {
        value = -value;
    }
    for (;;) {
        skip(p);
        const char op = **p;
        const int prec = op == '*' || op == '/' ? 2 : op == '+' || op == '-' ? 1 : 0;
        if (prec < min) {
            *out = value;
            return 1;
        }
        ++*p;
        double right;
        if (!expression(p, prec + 1, depth + 1U, &right) || (op == '/' && right == 0)) {
            return 0;
        }
        switch (op) {
            case '+': value += right; break;
            case '-': value -= right; break;
            case '*': value *= right; break;
            case '/': value /= right; break;
        }
        if (!(value >= -LIMIT && value <= LIMIT)) {
            return 0;
        }
    }
}

static int print_number(double value) {
    char buffer[24];
    char *end = buffer + sizeof(buffer);
    char *pos = end;
    *--pos = '\n';
    uint64_t scaled = (uint64_t)((value < 0 ? -value : value) * SCALE + 0.5);
    const int negative = value < 0 && scaled != 0;
    if (scaled % SCALE != 0) {
        for (unsigned digit = 0; digit < 6U; ++digit) {
            if (scaled % 10U != 0 || pos != end - 1) {
                *--pos = (char)('0' + scaled % 10U);
            }
            scaled /= 10U;
        }
        *--pos = '.';
    } else {
        scaled /= SCALE;
    }
    do {
        *--pos = (char)('0' + scaled % 10U);
        scaled /= 10U;
    } while (scaled != 0);
    if (negative) {
        *--pos = '-';
    }
    return write_all(1, pos, (size_t)(end - pos)) == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    char input[SCENE_ARG_MAX * SCENE_ARG_LENGTH];
    size_t size = 0;
    for (int i = 1; i < argc; ++i) {
        const size_t n = strlen(argv[i]);
        if (size + n + 1U >= sizeof(input)) {
            return 2;
        }
        input[size++] = ' ';
        memcpy(input + size, argv[i], n);
        size += n;
    }
    input[size] = 0;
    const char *p = input;
    double value;
    if (!expression(&p, 1, 0, &value) || *p != 0) {
        static const char error[] = "calc  invalid expression, division by zero or out of range\n";
        (void)write_all(2, error, sizeof(error) - 1U);
        return 2;
    }
    return print_number(value);
}
