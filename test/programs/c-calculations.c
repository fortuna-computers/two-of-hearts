/* The calculations of stdlib.h, search.h, UTF-8 and setjmp, from the C library. Ends with 0, or with the line of what
 * was wrong. With the argument "q" or "n" it only sorts 1,000 numbers 20 times, or prepares them, for the test to
 * measure. */
#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <search.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uchar.h>
#include <wchar.h>

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

/* ---- Sorting and searching ---- */

#define MOST 1000

/* An item of any size begins with its key; the rest of it must move with the key. */
static unsigned char items[MOST * 100];
static size_t item_size;

static unsigned key_of(const void *item)
{
    unsigned key = 0;

    memcpy(&key, item, item_size < sizeof key ? item_size : sizeof key); /* little-endian */
    return key;
}

static int compare_items(const void *a, const void *b)
{
    unsigned first = key_of(a), second = key_of(b);

    return (first > second) - (first < second);
}

/* The argument is what the keys are multiplied by, to sort backwards. */
static int compare_times(const void *a, const void *b, void *times)
{
    return compare_items(a, b) * *(int *)times;
}

static void set_item(size_t i, unsigned key)
{
    memset(items + i * item_size, (int)(key % 251), item_size);
    memcpy(items + i * item_size, &key, item_size < sizeof key ? item_size : sizeof key);
}

static int is_whole(const unsigned char *item)
{
    for (size_t i = sizeof(unsigned); i < item_size; i++)
        if (item[i] != key_of(item) % 251)
            return 0;
    return 1;
}

/* How the keys are before they are sorted. */
enum { MIXED, MANY_EQUAL, SORTED, BACKWARDS, ORDERS };

static unsigned key_before(int order, size_t i, size_t count)
{
    unsigned mixed = (unsigned)(i * 7919 % 1009);

    return order == MIXED ? mixed : order == MANY_EQUAL ? mixed % 5 : (unsigned)(order == SORTED ? i : count - i);
}

static int check_order(int order, size_t count, int times)
{
    static unsigned short before[65536], after[65536];
    unsigned most = item_size == 1 ? UCHAR_MAX : UINT_MAX;

    memset(before, 0, sizeof before);
    memset(after, 0, sizeof after);
    for (size_t i = 0; i < count; i++) {
        set_item(i, key_before(order, i, count) & most);
        before[key_of(items + i * item_size)]++;
    }
    set_item(count, 77); /* beyond the end: it must stay */
    if (times == 1)
        qsort(items, count, item_size, compare_items);
    else
        qsort_r(items, count, item_size, compare_times, &times);
    for (size_t i = 0; i < count; i++) {
        const unsigned char *item = items + i * item_size;

        NEED(is_whole(item) && (i == 0 || compare_items(item - item_size, item) * times <= 0));
        after[key_of(item)]++;
    }
    NEED(memcmp(before, after, sizeof before) == 0);
    NEED(key_of(items + count * item_size) == 77);
    return 0;
}

static int check_sorting(void)
{
    static const size_t sizes[] = { 1, 4, 100 }, counts[] = { 0, 1, 2, 3, MOST - 1 };

    for (size_t size = 0; size < sizeof sizes / sizeof sizes[0]; size++)
        for (size_t count = 0; count < sizeof counts / sizeof counts[0]; count++)
            for (int order = 0; order < ORDERS; order++) {
                item_size = sizes[size];
                int line = check_order(order, counts[count], 1);

                if (line == 0)
                    line = check_order(order, counts[count], -1);
                if (line != 0)
                    return line;
            }
    return 0;
}

/* CVE-2026-40200: where size_t has 32 bits, sorting over 11,405,773 items took the wrong one and wrote beyond an array.
 * There are no such items here: they are only compared by their addresses, as if all were in order but for the last,
 * which is the smallest. Two are really there, the last ones, since they change places. Where size_t has 64 bits no
 * computer has as many as it takes. */
#define LEONARDO_33 11405773 /* the largest tree of the algorithm that puts the next one 32 places away */

static unsigned char last_two[2];
static jmp_buf sorted_enough;
static int was_greater;
static const unsigned char *next_compared;

static int compare_places(const void *a, const void *b)
{
    if (was_greater) {
        next_compared = a;
        longjmp(sorted_enough, 1);
    }
    was_greater = b == last_two + 1;
    return was_greater;
}

static int check_sorting_many(void)
{
    if (sizeof(size_t) > 4)
        return 0;
    last_two[0] = 2;
    last_two[1] = 1;
    was_greater = 0;
    if (setjmp(sorted_enough) == 0) {
        qsort((void *)((uintptr_t)last_two - (LEONARDO_33 - 1)), LEONARDO_33 + 1, 1, compare_places);
        return __LINE__;
    }
    /* After they changed places, the one before the last goes down its own tree. The fault went on to the third. */
    NEED(next_compared == last_two);
    NEED(last_two[0] == 1 && last_two[1] == 2);
    return 0;
}

static int check_searching(void)
{
    static const int numbers[] = { 2, 4, 6, 8, 10 };
    int list[4] = { 5, 3 };
    size_t count = 2;
    struct place { struct place *next, *before; int number; } first = { .number = 1 }, second = { .number = 2 };
    int key;

    item_size = sizeof(int);
    for (key = 2; key <= 10; key += 2)
        NEED(bsearch(&key, numbers, 5, sizeof(int), compare_items) == &numbers[key / 2 - 1]);
    for (key = 1; key <= 11; key += 2)
        NEED(bsearch(&key, numbers, 5, sizeof(int), compare_items) == NULL);
    NEED(bsearch(&key, numbers, 0, sizeof(int), compare_items) == NULL);

    key = 3;
    NEED(lfind(&key, list, &count, sizeof(int), compare_items) == &list[1]);
    key = 7;
    NEED(lfind(&key, list, &count, sizeof(int), compare_items) == NULL && count == 2);
    NEED(lsearch(&key, list, &count, sizeof(int), compare_items) == &list[2] && count == 3 && list[2] == 7);

    insque(&first, NULL);
    insque(&second, &first);
    NEED(first.next == &second && second.before == &first && second.next == NULL);
    remque(&second);
    NEED(first.next == NULL);
    return 0;
}

/* ---- Numbers ---- */

/* Whether `function` gives this number, stops at this place and leaves this errno. */
#define READS(function, text, base, number, place, error)                                        \
    (errno = 0, function(text, &end, base) == (number) && end == (const char *)(text) + (place) && errno == (error))

static int check_reading_numbers(void)
{
    char *end;
    const char *text;
    char limit[8 * sizeof(long) + 2];

    NEED(READS(strtol, (text = " \t-42abc"), 10, -42, 5, 0) && READS(strtol, (text = "+7"), 10, 7, 2, 0));
    /* No number at all: POSIX lets errno be EINVAL, and musl does that. */
    NEED(READS(strtol, (text = "abc"), 10, 0, 0, EINVAL) && READS(strtol, (text = ""), 10, 0, 0, EINVAL));
    NEED(READS(strtol, (text = "  -"), 10, 0, 0, EINVAL));
    NEED(READS(strtol, (text = "0x1F"), 0, 31, 4, 0) && READS(strtol, (text = "0x1F"), 16, 31, 4, 0));
    NEED(READS(strtol, (text = "017"), 0, 15, 3, 0) && READS(strtol, (text = "19"), 0, 19, 2, 0));
    NEED(READS(strtol, (text = "0xg"), 0, 0, 1, 0) && READS(strtol, (text = "0x"), 16, 0, 1, 0)); /* only the 0 */
    NEED(READS(strtol, (text = "1012"), 2, 5, 3, 0) && READS(strtol, (text = "zZ!"), 36, 35 * 36 + 35, 2, 0));
    NEED(READS(strtol, (text = "1"), 1, 0, 0, EINVAL) && READS(strtol, (text = "1"), 37, 0, 0, EINVAL));

    NEED(READS(strtoll, (text = "9223372036854775807"), 10, LLONG_MAX, 19, 0));
    NEED(READS(strtoll, (text = "9223372036854775808"), 10, LLONG_MAX, 19, ERANGE));
    NEED(READS(strtoll, (text = "-9223372036854775808"), 10, LLONG_MIN, 20, 0));
    NEED(READS(strtoll, (text = "-9223372036854775809"), 10, LLONG_MIN, 20, ERANGE));
    NEED(READS(strtoull, (text = "18446744073709551615"), 10, ULLONG_MAX, 20, 0));
    NEED(READS(strtoull, (text = "18446744073709551616"), 10, ULLONG_MAX, 20, ERANGE));
    NEED(READS(strtoull, (text = "99999999999999999999999x"), 10, ULLONG_MAX, 23, ERANGE));
    NEED(READS(strtoull, (text = "-1"), 10, ULLONG_MAX, 2, 0)); /* C says so */

    /* long has the size of a pointer: its limits are written in base 2. */
    memset(limit, '1', sizeof limit);
    limit[8 * sizeof(long)] = '\0';
    NEED(READS(strtoul, limit, 2, ULONG_MAX, 8 * sizeof(long), 0));
    NEED(READS(strtol, limit, 2, LONG_MAX, 8 * sizeof(long), ERANGE));
    limit[8 * sizeof(long) - 1] = '\0';
    NEED(READS(strtol, limit, 2, LONG_MAX, 8 * sizeof(long) - 1, 0));
    memset(limit, '0', 8 * sizeof(long));
    limit[0] = '1';
    strcpy(limit + 8 * sizeof(long), "0");
    NEED(READS(strtoul, limit, 2, ULONG_MAX, 8 * sizeof(long) + 1, ERANGE)); /* one more than it can have */

    NEED(strtoimax("-12", NULL, 10) == -12 && strtoumax("12", NULL, 10) == 12);
    NEED(atoi(" -12x") == -12 && atol("34") == 34 && atoll("-5000000000") == -5000000000);
    return 0;
}

static int check_small_ones(void)
{
    volatile int minus = -17;

    NEED(abs(minus) == 17 && labs(minus) == 17 && llabs(-5000000000) == 5000000000 && imaxabs(minus) == 17);
    NEED(div(minus, 5).quot == -3 && div(minus, 5).rem == -2);
    NEED(ldiv(17, -5).quot == -3 && ldiv(17, -5).rem == 2);
    NEED(lldiv(-5000000001, 2).quot == -2500000000 && lldiv(-5000000001, 2).rem == -1);
    NEED(imaxdiv(9, 2).quot == 4 && imaxdiv(9, 2).rem == 1);
    return 0;
}

#define DRAWN 100

static int check_random(void)
{
    static long drawn[DRAWN];
    char state[64];
    unsigned seed = 5;
    unsigned short own[3] = { 1, 2, 3 }, same[3] = { 1, 2, 3 };
    int differ = 0;

    srand(42);
    for (int i = 0; i < DRAWN; i++) {
        drawn[i] = rand();
        NEED(drawn[i] >= 0 && drawn[i] <= RAND_MAX);
        differ += i > 0 && drawn[i] != drawn[i - 1];
    }
    srand(42);
    for (int i = 0; i < DRAWN; i++)
        NEED(rand() == drawn[i]);
    NEED(differ > DRAWN / 2);

    srandom(7);
    for (int i = 0; i < DRAWN; i++)
        drawn[i] = random();
    char *first = initstate(9, state, sizeof state); /* another series, and back to the first */
    random();
    NEED(first && setstate(first) == state);
    srandom(7);
    for (int i = 0; i < DRAWN; i++)
        NEED(random() == drawn[i]);

    NEED(rand_r(&seed) >= 0 && seed != 5);
    srand48(3);
    double part = drand48();
    long whole = lrand48(), any = mrand48();
    NEED(part >= 0 && part < 1 && whole >= 0);
    srand48(3);
    NEED(drand48() == part && lrand48() == whole && mrand48() == any);
    NEED(erand48(own) == erand48(same) && nrand48(own) == nrand48(same) && jrand48(own) == jrand48(same));
    return 0;
}

/* ---- UTF-8 ---- */

static const struct {
    const char *text;
    wchar_t character;
} characters[] = { { "A", 'A' }, { "\x7f", 0x7f }, { "\u00e9", 0xe9 }, { "\u07ff", 0x7ff }, { "\u0800", 0x800 },
                   { "\u20ac", 0x20ac }, { "\uffff", 0xffff }, { "\U00010000", 0x10000 }, { "\U0001f600", 0x1f600 },
                   { "\U0010ffff", 0x10ffff } };

static int check_characters(void)
{
    for (size_t i = 0; i < sizeof characters / sizeof characters[0]; i++) {
        const char *text = characters[i].text;
        size_t size = strlen(text);
        wchar_t read = 0;
        char written[MB_LEN_MAX];
        mbstate_t state = { 0 };

        NEED(mbtowc(&read, text, size) == (int)size && read == characters[i].character);
        NEED(mblen(text, size) == (int)size && wctomb(written, read) == (int)size && memcmp(written, text, size) == 0);

        /* Byte by byte, and from each place where it can be cut. */
        for (size_t at = 0; at + 1 < size; at++) {
            NEED(mbrtowc(&read, text + at, 1, &state) == (size_t)-2 && !mbsinit(&state));
        }
        NEED(mbrtowc(&read, text + size - 1, 1, &state) == 1 && read == characters[i].character && mbsinit(&state));
        for (size_t cut = 1; cut < size; cut++) {
            NEED(mbtowc(&read, text, cut) == -1);
            NEED(mbrtowc(&read, text, cut, &state) == (size_t)-2);
            NEED(mbrtowc(&read, text + cut, size - cut, &state) == size - cut && read == characters[i].character);
        }
    }
    return 0;
}

static int check_wrong_characters(void)
{
    /* A continuation alone, 2 bytes for what fits in 1, then in 2 and in 3, a surrogate, beyond the last, no second. */
    static const char *const wrong[] = { "\x80", "\xc0\x80", "\xc1\xbf", "\xe0\x80\x80", "\xe0\x9f\xbf",
                                         "\xf0\x80\x80\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80",
                                         "\xc3(", "\xff" };
    wchar_t read;
    char written[MB_LEN_MAX];

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        mbstate_t state = { 0 };

        errno = 0;
        NEED(mbtowc(&read, wrong[i], strlen(wrong[i])) == -1 && errno == EILSEQ);
        errno = 0;
        NEED(mbrtowc(&read, wrong[i], strlen(wrong[i]), &state) == (size_t)-1 && errno == EILSEQ);
    }
    errno = 0;
    NEED(wctomb(written, 0xd800) == -1 && errno == EILSEQ);
    NEED(wctomb(written, 0x110000) == -1);
    return 0;
}

static int check_texts(void)
{
    static const char text[] = "a\u00e9\u20ac\U0001f600";
    static const wchar_t wide[] = { 'a', 0xe9, 0x20ac, 0x1f600, 0 };
    wchar_t read[8];
    char written[16];
    const char *from = text;
    const wchar_t *from_wide = wide;
    mbstate_t state = { 0 };
    char16_t halves[2];
    char32_t whole;

    NEED(mbstowcs(read, text, 8) == 4 && memcmp(read, wide, sizeof wide) == 0 && mbstowcs(NULL, text, 0) == 4);
    NEED(wcstombs(written, wide, sizeof written) == 10 && strcmp(written, text) == 0);
    NEED(wcstombs(written, wide, 5) == 3); /* never half a character */
    NEED(mbsrtowcs(read, &from, 2, &state) == 2 && from == text + 3);
    NEED(mbsrtowcs(read, &from, 8, &state) == 2 && from == NULL && read[1] == 0x1f600);
    NEED(wcsrtombs(written, &from_wide, sizeof written, &state) == 10 && from_wide == NULL);
    from = text;
    NEED(mbsnrtowcs(read, &from, 3, 8, &state) == 2 && from == text + 3);
    from_wide = wide;
    NEED(wcsnrtombs(written, &from_wide, 2, sizeof written, &state) == 3 && from_wide == wide + 2);
    NEED(mbstowcs(read, "a\xff", 8) == (size_t)-1);

    NEED(btowc('a') == 'a' && btowc(EOF) == WEOF && btowc(0xe9) == WEOF && wctob('a') == 'a' && wctob(0xe9) == EOF);

    /* In UTF-16 it is two halves, and the second comes without reading more. */
    memset(&state, 0, sizeof state);
    NEED(mbrtoc16(&halves[0], text + 6, 4, &state) == 4 && mbrtoc16(&halves[1], "", 1, &state) == (size_t)-3);
    NEED(halves[0] == 0xd83d && halves[1] == 0xde00);
    NEED(c16rtomb(written, halves[0], &state) == 0 && c16rtomb(written, halves[1], &state) == 4);
    NEED(memcmp(written, text + 6, 4) == 0);
    NEED(mbrtoc32(&whole, text + 3, 3, &state) == 3 && whole == 0x20ac && c32rtomb(written, whole, &state) == 3);
    return 0;
}

/* ---- setjmp ---- */

static jmp_buf back;

/* A function gives its caller back the registers that it uses; one that longjmp leaves doesn't, and setjmp has to. So
 * these are filled with something else first. */
static __attribute__((noinline)) void leave(int result)
{
#ifdef __riscv
    __asm__ volatile("li s2, -1\n li s3, -1\n li s4, -1\n li s5, -1\n li s6, -1\n li s7, -1\n"
                     "li s8, -1\n li s9, -1\n li s10, -1\n li s11, -1\n"
                     "fmv.w.x fs0, s2\n fmv.w.x fs1, s2\n fmv.w.x fs2, s2\n fmv.w.x fs3, s2\n"
                     "fmv.w.x fs4, s2\n fmv.w.x fs5, s2\n fmv.w.x fs6, s2\n fmv.w.x fs7, s2\n"
                     "fmv.w.x fs8, s2\n fmv.w.x fs9, s2\n fmv.w.x fs10, s2\n fmv.w.x fs11, s2\n"
                     ::: "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "fs0", "fs1", "fs2", "fs3",
                     "fs4", "fs5", "fs6", "fs7", "fs8", "fs9", "fs10", "fs11");
#elif defined(__aarch64__)
    __asm__ volatile("fmov d8, xzr\n fmov d9, xzr\n fmov d10, xzr\n fmov d11, xzr\n"
                     "fmov d12, xzr\n fmov d13, xzr\n fmov d14, xzr\n fmov d15, xzr\n"
                     ::: "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15");
#endif
    longjmp(back, result);
}

/* Three functions deep. What they do after the call is never done. */
static volatile int came_back;

static __attribute__((noinline)) void second(int result)
{
    leave(result);
    came_back = 1;
}

static __attribute__((noinline)) void first(int result)
{
    second(result);
    came_back = 1;
}

static __attribute__((noinline)) int jump(int result)
{
    int given = setjmp(back);

    if (given == 0)
        first(result);
    return given;
}

static int check_jumps(void)
{
    volatile float start = 1.5f;
    volatile int whole_start = 3;
    float a = start, b = a * 2, c = a * 3, d = a * 4, e = a * 5, f = a * 6, g = a * 7, h = a * 8, i = a * 9, j = a * 10;
    float k = a * 11, l = a * 12;
    int m = whole_start, n = m * 2, o = m * 3, p = m * 4, q = m * 5, r = m * 6, s = m * 7, t = m * 8, u = m * 9;

    NEED(jump(5) == 5);
    NEED(jump(0) == 1); /* never 0, or it would look like the first time */
    NEED(jump(-3) == -3 && !came_back);
    /* All were kept in registers meanwhile, if the processor has enough. */
    NEED(a == 1.5f && b == 3 && c == 4.5f && d == 6 && e == 7.5f && f == 9 && g == 10.5f && h == 12);
    NEED(i == 13.5f && j == 15 && k == 16.5f && l == 18);
    NEED(m == 3 && n == 6 && o == 9 && p == 12 && q == 15 && r == 18 && s == 21 && t == 24 && u == 27);
    return 0;
}

/* ---- Time ---- */

static int compare_numbers(const void *a, const void *b)
{
    int first = *(const int *)a, second = *(const int *)b;

    return (first > second) - (first < second);
}

static int sort_often(int sorts)
{
    static int numbers[1000];

    for (int times = 0; times < 20; times++) {
        srand(1);
        for (int i = 0; i < 1000; i++)
            numbers[i] = rand();
        if (sorts)
            qsort(numbers, 1000, sizeof(int), compare_numbers);
    }
    return 0;
}

int main(int count, char **args)
{
    int (*const checks[])(void) = { check_sorting, check_sorting_many, check_searching, check_reading_numbers,
                                    check_small_ones, check_random, check_characters, check_wrong_characters,
                                    check_texts, check_jumps };

    if (count > 1 && args[1][0] != '\0')
        return sort_often(args[1][0] == 'q');
    for (size_t i = 0; i < sizeof checks / sizeof checks[0]; i++) {
        int line = checks[i]();

        if (line != 0)
            return line;
    }
    return 0;
}
