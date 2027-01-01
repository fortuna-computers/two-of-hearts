/* printf and scanf, from core.1. The first argument is a letter that says what to do. Ends with 0, or with the line of
 * what was wrong; in the table, with 10000 and the number of the case. */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#include "c-children.h"

#define PATH "/tmp/c-printf"

#define FAILS(call, with) (errno = 0, (call) == -1 && errno == (with))

static char text[2000];

/* ---- printf ---- */

static int differs(int number, const char *want)
{
    FILE *log = fopen("/dev/log", "w");

    if (log) {
        fprintf(log, "case %d: \"%.200s\", and not \"%.200s\"\n", number, text, want);
        fclose(log);
    }
    return 10000 + number;
}

/* With what the PC's snprintf gives. */
static int table(void)
{
#define CASE(number, want, ...)                                                                        \
    if (snprintf(text, sizeof text, __VA_ARGS__) != (int)sizeof want - 1 || strcmp(text, want) != 0)   \
        return differs(number, want);
#include "c-printf.h"
#undef CASE
    return 0;
}

#define GIVES(want, ...) (snprintf(text, sizeof text, __VA_ARGS__) == (int)strlen(want) && strcmp(text, want) == 0)

/* What differs between C libraries, or can't be in a table. */
static int others(void)
{
    signed char hh = -1;
    short h = -1;
    int n = -1;
    long l = -1;
    long long ll = -1;
    size_t z = 7;

    NEED(GIVES("abcde", "a%hhnb%hnc%nd%lne%lln%zn", &hh, &h, &n, &l, &ll, &z));
    NEED(hh == 1 && h == 2 && n == 3 && l == 4 && ll == 5 && z == 5);

    NEED(GIVES("0x1234", "%p", (void *)0x1234));
    NEED(GIVES("(null)", "%s", (char *)NULL));
    errno = ENOENT;
    NEED(GIVES("No such file or directory: 2", "%m: %d", 2));
    /* The PC's begins with 0x0. in the first, and leaves out the zeros in the second. */
    NEED(GIVES("0x1p-1074 1.00000e+06", "%a %#g", 5e-324, 1e6));
    NEED(GIVES("1.500000 -inf 0x1p+1", "%Lf %Lg %La", 1.5L, -(long double)INFINITY, 2.0L));
    NEED(GIVES("0.10000000000000001", "%.17Lg", (long double)0.1));

    NEED(GIVES("a\u00e9\u4e2d|  \u00e9|\u4e2d  |", "%ls|%4ls|%-5lc|", L"a\u00e9\u4e2d", L"\u00e9", (wint_t)0x4e2d));
    NEED(GIVES("\u00e9", "%.3S", L"\u00e9\u4e2d")); /* never half a character */
    NEED(FAILS(snprintf(text, sizeof text, "%ls", (wchar_t[]){ 0xd800, 0 }), EILSEQ));
    return 0;
}

static int print_to(int (*print)(char *, size_t, const char *, va_list), char *to, size_t size, const char *format, ...)
{
    va_list list;

    va_start(list, format);

    int length = print(to, size, format, list);

    va_end(list);
    return length;
}

static int lengths(void)
{
    char small[8] = "1234567", *made;

    NEED(snprintf(small, 5, "%s", "abcdefgh") == 8 && memcmp(small, "abcd\0", 5) == 0 && small[5] == '6');
    NEED(snprintf(small, 1, "%d", 12345) == 5 && small[0] == '\0' && small[1] == 'b');
    small[0] = 'x';
    NEED(snprintf(small, 0, "%.1f", 12.34) == 4 && small[0] == 'x' && snprintf(NULL, 0, "%5d", 1) == 5);
    NEED(print_to(vsnprintf, small, 4, "%d%d", 12, 34) == 4 && strcmp(small, "123") == 0);
    NEED(sprintf(small, "%03d", 7) == 3 && strcmp(small, "007") == 0);

    NEED(asprintf(&made, "%s=%0500d", "n", 1) == 502 && strlen(made) == 502 && made[501] == '1');
    free(made);

    NEED(FAILS(snprintf(small, 1, "%2147483647d%d", 1, 1), EOVERFLOW));
    NEED(FAILS(snprintf(small, 1, "%99999999999d", 1), EOVERFLOW));
    NEED(FAILS(snprintf(small, 1, "%y", 1), EINVAL));
    return 0;
}

/* To a FILE, and to the number of an open file. */
static int to_files(void)
{
    FILE *f = fopen(PATH, "w");

    NEED(f && fprintf(f, "%d ", 1) == 2 && fputs("two ", f) >= 0 && fprintf(f, "%.1f\n", 3.0) == 4);
    NEED(fflush(f) == 0 && file_is(PATH, "1 two 3.0\n"));
    NEED(dprintf(fileno(f), "%s, %0200d", "four", 5) == 206 && setvbuf(f, NULL, _IONBF, 0) == 0);
    NEED(fprintf(f, "%0100d", 6) == 100 && fclose(f) == 0);
    NEED((f = fopen(PATH, "r")) && fgets(text, sizeof text, f) && fgets(text, sizeof text, f) && strlen(text) == 306);
    NEED(memcmp(text, "four, 000", 9) == 0 && text[205] == '5' && text[206] == '0' && text[305] == '6');
    NEED(fprintf(f, "%d", 1) == -1 && ferror(f) && fclose(f) == 0); /* only to read */
    NEED(printf("%s\n", "to nobody") == 10 && remove(PATH) == 0);
    return 0;
}

/* ---- perror: it writes in a file, in place of stderr ---- */

static int errors(void)
{
    NEED(freopen(PATH, "w", stderr) == stderr);
    errno = ENOENT;
    perror("file");
    NEED(errno == ENOENT);
    errno = 0;
    perror(NULL);
    errno = EINVAL;
    perror("");
    NEED(file_is(PATH, "file: No such file or directory\nNo error information\nInvalid argument\n"));
    NEED(fclose(stderr) == 0 && remove(PATH) == 0);
    return 0;
}

/* ---- scanf ---- */

static int scan_numbers(void)
{
    int a = 0, b = 0, c = 0, n = -1;
    unsigned u = 0, x = 0, o = 0;
    signed char hh = 0;
    short h = 0;
    long l = 0;
    long long ll = 0;
    intmax_t j = 0;
    size_t z = 0;
    void *p = NULL;
    float f = 0;
    double d = 0;
    long double ld = 0;

    NEED(sscanf(" 12 -7+5", "%d%d%d", &a, &b, &c) == 3 && a == 12 && b == -7 && c == 5);
    NEED(sscanf("0x1f 017 9", "%i%i%i", &a, &b, &c) == 3 && a == 31 && b == 15 && c == 9);
    NEED(sscanf("4000000000 ff 0XAb 17", "%u%x%*x%o", &u, &x, &o) == 3 && u == 4000000000 && x == 255 && o == 15);
    NEED(sscanf("-5 -300 -70000 -5000000000 7 8", "%hhd%hd%ld%lld%jd%zu", &hh, &h, &l, &ll, &j, &z) == 6);
    NEED(hh == -5 && h == -300 && l == -70000 && ll == -5000000000 && j == 7 && z == 8);
    NEED(sscanf("0x1234", "%p", &p) == 1 && p == (void *)0x1234);

    NEED(sscanf("1.5 -2e3 0.1", "%f%lf%Lf", &f, &d, &ld) == 3 && f == 1.5f && d == -2000 && (double)ld == 0.1);
    NEED(sscanf("0x1.8p1 inf nan", "%lf%f%Lf", &d, &f, &ld) == 3 && d == 3 && isinf(f) && isnan((double)ld));
    NEED(sscanf("16777217.0000000001", "%f", &f) == 1 && f == 16777218); /* rounded once */

    /* Widths, what is left out, and how much was read. */
    NEED(sscanf("12345", "%2d%*1d%d%n", &a, &b, &n) == 2 && a == 12 && b == 45 && n == 5);
    NEED(sscanf("3.14159", "%4lf%n%d", &d, &n, &a) == 2 && d == 3.14 && n == 4 && a == 159);
    NEED(sscanf("7:8", "%2$d:%1$d", &a, &b) == 2 && a == 8 && b == 7);
    NEED(sscanf("50% x", "%d%% %n", &a, &n) == 1 && a == 50 && n == 4);

    /* What doesn't match, and the end. */
    NEED(sscanf("1 x", "%d%d", &a, &b) == 1 && sscanf("x", "%d", &a) == 0 && sscanf("", "%d", &a) == EOF);
    NEED(sscanf("  ", "%d", &a) == EOF && sscanf("1", "%d%d", &a, &b) == 1 && sscanf("1,2", "%d;%d", &a, &b) == 1);
    NEED(sscanf("0x", "%x", &x) == 0 && sscanf("1e+", "%lf", &d) == 0 && sscanf("-", "%d", &a) == 0);
    return 0;
}

static int scan_texts(void)
{
    char a[20], b[20], letter = 0, *made = NULL;
    wchar_t wide[8], *wide_made = NULL;
    int number = 0;

    NEED(sscanf(" one two", "%s%s", a, b) == 2 && strcmp(a, "one") == 0 && strcmp(b, "two") == 0);
    NEED(sscanf("abcdef", "%3s%c%2c", a, &letter, b) == 3 && strcmp(a, "abc") == 0 && letter == 'd' && b[1] == 'f');
    NEED(sscanf("x yz", "%*c%c", &letter) == 1 && letter == ' ' && sscanf("a", "%2c", a) == 0);
    NEED(sscanf("hello World]-9", "%[a-z] %[^]]%[]-]%d", a, b, text, &number) == 4);
    NEED(strcmp(a, "hello") == 0 && strcmp(b, "World") == 0 && strcmp(text, "]-") == 0 && number == 9);
    NEED(sscanf("ABC", "%[a-z]", a) == 0 && sscanf("12ab", "%5[0-9]%[a-]", a, b) == 2 && strcmp(b, "a") == 0);

    memset(text, 'm', 500);
    strcpy(text + 500, " 5");
    NEED(sscanf(text, "%ms%d", &made, &number) == 2 && strlen(made) == 500 && number == 5);
    free(made);
    NEED(sscanf("k=v", "%m[a-z]=%*s", &made) == 1 && strcmp(made, "k") == 0);
    free(made);

    NEED(sscanf("\u00e9\u4e2d x", "%ls", wide) == 1 && wcscmp(wide, L"\u00e9\u4e2d") == 0);
    NEED(sscanf("\u4e2d", "%mls", &wide_made) == 1 && wcslen(wide_made) == 1 && wide_made[0] == 0x4e2d);
    free(wide_made);
    NEED(sscanf("\xff", "%ls", wide) == EOF);
    return 0;
}

/* Of a file, what a call doesn't take is there for the next one. */
static int scan_files(void)
{
    FILE *f;
    int a = 0, b = 0;
    double d = 0;

    NEED(make_file(PATH, "10 20abc\n-x 1.5e 7\nlast 3") && (f = fopen(PATH, "r")));
    NEED(fscanf(f, "%d%d", &a, &b) == 2 && a == 10 && b == 20 && fgetc(f) == 'a' && ftell(f) == 6);
    NEED(fscanf(f, "%d", &a) == 0 && fscanf(f, "%s", text) == 1 && strcmp(text, "bc") == 0);
    NEED(fscanf(f, "%d", &a) == 0 && fgetc(f) == 'x'); /* only one character goes back: the - is gone */
    NEED(fscanf(f, "%lf", &d) == 0 && fscanf(f, "%d", &a) == 1 && a == 7);
    NEED(fscanf(f, " last%n %d", &b, &a) == 1 && b == 5 && a == 3 && feof(f) && fscanf(f, "%d", &a) == EOF);
    NEED(fclose(f) == 0);

    /* Numbers across the end of the buffer, which has 1 KB. */
    NEED((f = fopen(PATH, "w+")));
    for (int i = 0; i < 2000; i++)
        NEED(fprintf(f, "%d %.3f\n", i * 1000, i / 8.0) > 0);
    rewind(f);
    for (int i = 0; i < 2000; i++)
        NEED(fscanf(f, "%d%lf", &a, &d) == 2 && a == i * 1000 && d == i / 8.0);
    NEED(fscanf(f, "%d", &a) == EOF && !ferror(f) && fclose(f) == 0 && remove(PATH) == 0);
    NEED(scanf("%d", &a) == EOF && feof(stdin));
    return 0;
}

/* ---- Wide texts: the few functions that core.1 needs ---- */

static int wide(void)
{
    wchar_t to[6] = L"xxxxx";

    NEED(wcslen(L"") == 0 && wcslen(L"a\u4e2d") == 2 && wcsnlen(L"abc", 2) == 2 && wcsnlen(L"abc", 9) == 3);
    NEED(wcscmp(L"ab", L"ab") == 0 && wcscmp(L"ab", L"b") < 0 && wcscmp(L"ab", L"a") > 0);
    NEED(wcscpy(to, L"ab") == to && wcscmp(to, L"ab") == 0 && to[3] == L'x');
    NEED(wcsncpy(to, L"c", 4) == to && to[0] == L'c' && to[3] == 0 && to[4] == L'x');
    NEED(wmemset(to, L'z', 2) == to && wmemchr(to, L'x', 5) == to + 4 && !wmemchr(to, L'q', 5));
    NEED(wmemcpy(to, L"12", 2) == to && to[0] == L'1' && to[1] == L'2' && to[2] == 0);
    return 0;
}

/* ---- Threads ---- */

#define THREADS 4
#define LINES 200

typedef struct {
    FILE *f;
    int number;
    bool worked;
} Writer;

static void write_lines(void *data)
{
    Writer *w = data;

    w->worked = true;
    for (int i = 0; i < LINES; i++)
        w->worked &= fprintf(w->f, "%d %s %.3f %*d\n", w->number, "line", i / 8.0, 5 + i % 40, i) > 0;
}

static int threads(void)
{
    Writer writers[THREADS];
    int numbers[THREADS], next[THREADS] = { 0 }, number, i, size;
    double decimal;
    FILE *f = fopen(PATH, "w+");

    NEED(f);
    for (i = 0; i < THREADS; i++) {
        writers[i] = (Writer){ f, i, false };
        NEED(b2h_thread_start(write_lines, &writers[i], &numbers[i]) == OK);
    }
    for (i = 0; i < THREADS; i++)
        NEED(b2h_thread_wait(numbers[i], SOON) == OK && writers[i].worked);
    rewind(f);
    while (fgets(text, sizeof text, f)) {
        NEED(sscanf(text, "%d line %lf %d\n%n", &number, &decimal, &i, &size) == 3 && size == (int)strlen(text));
        NEED(number >= 0 && number < THREADS && i == next[number]++ && decimal == i / 8.0);
    }
    for (i = 0; i < THREADS; i++)
        NEED(next[i] == LINES);
    NEED(fclose(f) == 0 && remove(PATH) == 0);
    return 0;
}

/* ---- What it costs ---- */

static int many_whole(void)
{
    for (int i = 0; i < 10000; i++)
        if (printf("%d\n", i) < 0)
            return __LINE__;
    return 0;
}

static int many_decimals(void)
{
    for (int i = 0; i < 10000; i++)
        if (printf("%.3f\n", i * 1.1) < 0)
            return __LINE__;
    return 0;
}

enum { MARKED = 12 * 1024 };

/* Both have their array in the same place, below the function that calls them. */
__attribute__((noinline)) static void mark_stack(void)
{
    volatile char below[MARKED];

    for (size_t i = 0; i < MARKED; i++)
        below[i] = 0x5a;
    __asm__ volatile("" : : "r"(below) : "memory"); /* so that GCC keeps them */
}

__attribute__((noinline)) static int used_stack(void)
{
    volatile char below[MARKED];
    size_t unused = 0;

    __asm__ volatile("" : : "r"(below) : "memory"); /* so that GCC doesn't say that nothing was written there */
    while (unused < MARKED && below[unused] == 0x5a)
        unused++;
    return (int)(MARKED - unused);
}

/* The bytes of stack that a printf takes, with its decimal or without. */
static int stack_of_printf(bool decimal)
{
    mark_stack();
    if (decimal)
        printf("%.3f\n", 1234.5678);
    else
        printf("%d\n", 1234);
    return used_stack();
}

int main(int count, char **args)
{
    switch (count > 1 ? args[1][0] : '\0') {
    case 't': return table();
    case 'o': return others();
    case 'l': return lengths();
    case 'f': return to_files();
    case 'e': return errors();
    case 'n': return scan_numbers();
    case 's': return scan_texts();
    case 'r': return scan_files();
    case 'w': return wide();
    case 'h': return threads();
    case 'N': return 0; /* only for its time */
    case 'I': return many_whole();
    case 'D': return many_decimals();
    case 'i': return stack_of_printf(false);
    case 'd': return stack_of_printf(true);
    default: return 1;
    }
}
