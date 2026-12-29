/* Print each prime below the optional upper bound (2 through 4096).
 * The array is zero-initialized BSS and indexing works on bytes. */
char composite[4096];

void decimal(long n) {
    if (n >= 10) decimal(n / 10);
    char digit = (char)('0' + n % 10);
    if (write_all(1, &digit, 1)) _Exit(1);
}

int main(int argc, char **argv) {
    long end = 32;
    if (argc > 2) return 2;
    if (argc == 2) {
        char *s = argv[1];
        end = 0;
        while (*s) {
            if (*s < '0' || *s > '9') return 2;
            end = end * 10 + *s - '0';
            if (end > 4096) return 2;
            s = s + 1;
        }
        if (end < 2) return 2;
    }
    for (long i = 2; i < end; i = i + 1) {
        if (composite[i]) continue;
        decimal(i);
        if (puts("")) return 1;
        for (long j = i * i; j < end; j = j + i) composite[j] = 1;
    }
    return 0;
}
