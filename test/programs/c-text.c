/* Regular expressions, wide characters and iconv, from text.1. The first argument is a letter that says what to do.
 * Ends with 0, or with the line of what was wrong; in the tables, with 10000, 20000, ... and the number of the case. */
#define _GNU_SOURCE
#include <errno.h>
#include <fnmatch.h>
#include <iconv.h>
#include <inttypes.h>
#include <limits.h>
#include <locale.h>
#include <regex.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <wchar.h>
#include <wctype.h>

#include "c-children.h"
#include "program.h"

#define GROUPS 5
#define NO_ICONV ((iconv_t)-1)
#define COUNT(list) (sizeof(list) / sizeof(list)[0])

typedef struct {
    const char *pattern;
    int flags;
    const char *text;
    int when;          /* the flags of regexec */
    int error;         /* of regcomp */
    const char *found; /* the whole and each group, from-to; NULL: it doesn't match */
} Expression;

typedef struct {
    const char *pattern, *name;
    int flags;
    bool matches;
} Name;

typedef struct {
    const char *set, *bytes;
    size_t size;
    const char *text; /* the same, in UTF-8 */
    enum { READ_ONLY, SAME, ROUND } back; /* ROUND: other bytes, which give the same text */
} Encoded;

typedef struct {
    const char *set;
    int first[2], second[2]; /* the first and the last of each byte */
    int skipped[5];          /* pairs */
    uint32_t sum;            /* of each pair that is a character, with its UTF-8 */
} Pairs;

#include "c-text.h"

/* What the PC's C library finds too, but where it says so. */
static const Expression expressions[] = {
    { "abc", 0, "xxabcxx", 0, 0, "2-5" },
    { "abc", 0, "xxabxx", 0, 0, NULL },
    { "", REG_EXTENDED, "abc", 0, 0, "0-0" },
    { "a.c", REG_EXTENDED, "a\nc abc", 0, 0, "0-3" },
    { "^b", REG_EXTENDED, "ab", 0, 0, NULL },
    { "^a", REG_EXTENDED, "ab", 0, 0, "0-1" },
    { "b$", REG_EXTENDED, "ab", 0, 0, "1-2" },
    { "a$", REG_EXTENDED, "ab", 0, 0, NULL },
    { "^$", REG_EXTENDED, "", 0, 0, "0-0" },
    { "^", 0, "abc", 0, 0, "0-0" },
    { "$", 0, "abc", 0, 0, "3-3" },
    { "a+b", 0, "aab a+b", 0, 0, "4-7" },
    { "(a)", 0, "a (a)", 0, 0, "2-5" },
    { "\\(a*\\)b\\1", 0, "aabaa", 0, 0, "0-5 0-2" },
    { "a\\{2,3\\}", 0, "aaaaa", 0, 0, "0-3" },
    { "*a", 0, "b*a", 0, 0, "1-3" },
    { "\\(ab\\)*c", 0, "ababc", 0, 0, "0-5 2-4" },
    { "a\\{2\\}", 0, "a aa", 0, 0, "2-4" },
    { "\\(^a\\)", 0, "ba", 0, 0, NULL },
    { "a^b$c", 0, "a^b$c", 0, 0, "0-5" },
    { "a|ab|abc", REG_EXTENDED, "xabcd", 0, 0, "1-4" },
    { "(a|ab)(c|bcd)(d*)", REG_EXTENDED, "abcd", 0, 0, "0-4 0-1 1-4 4-4" },
    { "(a*)(ab)*(b*)", REG_EXTENDED, "abb", 0, 0, "0-3 0-0 0-2 2-3" }, /* musl's: POSIX says 0-3 0-1 - 1-3 */
    { "((a)|(b))*", REG_EXTENDED, "ab", 0, 0, "0-2 1-2 - 1-2" }, /* glibc keeps 0-1, of the round before */
    { "(a)(b)(c)(d)", REG_EXTENDED, "abcd", 0, 0, "0-4 0-1 1-2 2-3 3-4" },
    { "(a(b)?)+", REG_EXTENDED, "aba", 0, 0, "0-3 2-3" }, /* the same: 1-2 */
    { "x(y)?z", REG_EXTENDED, "xz", 0, 0, "0-2" },
    { "()b", REG_EXTENDED, "ab", 0, 0, "1-2 1-1" },
    { "(foo|bar)+", REG_EXTENDED, "foobarx", 0, 0, "0-6 3-6" },
    { "ab*c", REG_EXTENDED, "ac", 0, 0, "0-2" },
    { "ab+c", REG_EXTENDED, "ac abbc", 0, 0, "3-7" },
    { "ab?c", REG_EXTENDED, "abbc abc", 0, 0, "5-8" },
    { "a{3}", REG_EXTENDED, "aaaa", 0, 0, "0-3" },
    { "a{2,}", REG_EXTENDED, "a aaaa", 0, 0, "2-6" },
    { "(ab){2,3}", REG_EXTENDED, "abababab", 0, 0, "0-6 4-6" },
    { "a{0}b", REG_EXTENDED, "ab", 0, 0, "1-2" },
    { "(a{1,2}){2}", REG_EXTENDED, "aaaaa", 0, 0, "0-4 2-4" },
    { "[0-9]{1,3}(\\.[0-9]{1,3}){3}", REG_EXTENDED, "at 192.168.1.20:80", 0, 0, "3-15 12-15" },
    { "[a-c]+", REG_EXTENDED, "xxabcabd", 0, 0, "2-7" },
    { "[^a-c]+", REG_EXTENDED, "abcxyz", 0, 0, "3-6" },
    { "[]a]+", REG_EXTENDED, "x]a]", 0, 0, "1-4" },
    { "[^]a]", REG_EXTENDED, "]ab", 0, 0, "2-3" },
    { "[a-]+", REG_EXTENDED, "b-a-", 0, 0, "1-4" },
    { "[[:digit:]]+", REG_EXTENDED, "abc123", 0, 0, "3-6" },
    { "[[:alpha:]_][[:alnum:]_]*", REG_EXTENDED, "9 name_1", 0, 0, "2-8" },
    { "[[:space:]]", REG_EXTENDED, "a\tb", 0, 0, "1-2" },
    { "[[:upper:][:digit:]]+", REG_EXTENDED, "abC3d", 0, 0, "2-4" },
    { "[[.-.]]", REG_EXTENDED, "a-b", 0, REG_ECOLLATE, NULL }, /* musl has neither of these two */
    { "[[=a=]]", REG_EXTENDED, "ba", 0, REG_ECOLLATE, NULL },
    { "a\\.b", REG_EXTENDED, "axb a.b", 0, 0, "4-7" },
    { "[\\.]", REG_EXTENDED, "a\\b", 0, 0, "1-2" },
    { "HeLLo", REG_EXTENDED | REG_ICASE, "say hEllO", 0, 0, "4-9" },
    { "[a-f]+", REG_EXTENDED | REG_ICASE, "xxDEADbeef", 0, 0, "2-10" },
    { "^b$", REG_EXTENDED | REG_NEWLINE, "a\nb\nc", 0, 0, "2-3" },
    { "a.b", REG_EXTENDED | REG_NEWLINE, "a\nb", 0, 0, NULL },
    { "[^x]b", REG_EXTENDED | REG_NEWLINE, "\nb", 0, 0, NULL },
    { "^a", REG_EXTENDED, "ab", REG_NOTBOL, 0, NULL },
    { "b$", REG_EXTENDED, "ab", REG_NOTEOL, 0, NULL },
    { "^.$", REG_EXTENDED, "é", 0, 0, "0-2" },
    { "^...$", REG_EXTENDED, "日本語", 0, 0, "0-9" },
    { "[à-ü]+", REG_EXTENDED, "ação é", 0, 0, "1-5" },
    { "AÇÃO", REG_EXTENDED | REG_ICASE, "ação", 0, 0, "0-6" },
    { "(é+)x", REG_EXTENDED, "aééx", 0, 0, "1-6 1-5" },
    { "[^é]", REG_EXTENDED, "éa", 0, 0, "2-3" },
    { "[[:alpha:]]+", REG_EXTENDED, "1żółć2", 0, 0, "1-9" },
    { "ж|я", REG_EXTENDED, "мяч", 0, 0, "2-4" },
    { "😀{2}", REG_EXTENDED, "a😀😀", 0, 0, "1-9" },
    { "(", REG_EXTENDED, "", 0, REG_EPAREN, NULL },
    { "\\(", 0, "", 0, REG_EPAREN, NULL },
    { "[a", REG_EXTENDED, "", 0, REG_EBRACK, NULL },
    { "a{2", REG_EXTENDED, "", 0, REG_BADBR, NULL }, /* glibc: REG_EBRACE */
    { "a{3,2}", REG_EXTENDED, "", 0, REG_BADBR, NULL },
    { "[b-a]", REG_EXTENDED, "", 0, REG_ERANGE, NULL },
    { "[[:nothing:]]", REG_EXTENDED, "", 0, REG_ECTYPE, NULL },
    { "a\\", REG_EXTENDED, "", 0, REG_EESCAPE, NULL },
    { "\\(a\\)\\2", 0, "", 0, REG_ESUBREG, NULL },
    { "a{1,99999}", REG_EXTENDED, "", 0, REG_BADBR, NULL },
    { "*a", REG_EXTENDED, "a", 0, REG_BADRPT, NULL },
};

static const Name names[] = {
    { "*.c", "main.c", 0, true },
    { "*.c", "main.h", 0, false },
    { "?", "ab", 0, false },
    { "a?c", "abc", 0, true },
    { "*", "", 0, true },
    { "[a-c]x", "bx", 0, true },
    { "[!a-c]x", "bx", 0, false },
    { "[!a-c]x", "dx", 0, true },
    { "[]-]", "-", 0, true },
    { "\\*", "*", 0, true },
    { "\\*", "a", 0, false },
    { "\\a", "\\a", FNM_NOESCAPE, true },
    { "*", "a/b", 0, true },
    { "*", "a/b", FNM_PATHNAME, false },
    { "*/b", "a/b", FNM_PATHNAME, true },
    { "*", ".hidden", FNM_PERIOD, false },
    { ".*", ".hidden", FNM_PERIOD, true },
    { "a/*", "a/.b", FNM_PATHNAME | FNM_PERIOD, false },
    { "a", "a/b/c", FNM_LEADING_DIR, true },
    { "READ*", "readme", FNM_CASEFOLD, true },
    { "[[:digit:]]*", "1a", 0, true },
    { "a*b*c*d", "axxbyyczzd", 0, true },
    { "a*b*c*d", "axxbyyczz", 0, false },
    { "?", "é", 0, true },
    { "[à-ü]", "é", 0, true },
    { "*語", "日本語", 0, true },
    { "[a", "[a", 0, true },
};

static void to_log(const char *format, const char *first, const char *second)
{
    FILE *log = fopen("/dev/log", "w");

    if (log) {
        fprintf(log, format, first, second);
        fclose(log);
    }
}

static int64_t now_us(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * INT64_C(1000000) + now.tv_nsec / 1000;
}

/* ---- Regular expressions and patterns ---- */

/* "0-3 1-2", without the last groups that have nothing. */
static void describe(const regmatch_t *groups, char *to)
{
    size_t last = GROUPS;

    while (last > 0 && groups[last - 1].rm_so < 0)
        last--;
    *to = '\0';
    for (size_t i = 0; i < last; i++) {
        to += sprintf(to, i > 0 ? " " : "");
        to += groups[i].rm_so < 0 ? sprintf(to, "-") : sprintf(to, "%d-%d", (int)groups[i].rm_so, (int)groups[i].rm_eo);
    }
}

static int match(void)
{
    for (size_t i = 0; i < COUNT(expressions); i++) {
        const Expression *x = &expressions[i];
        regmatch_t groups[GROUPS];
        regex_t compiled;
        char found[100] = "nothing";
        int error = regcomp(&compiled, x->pattern, x->flags);

        if (error == 0) {
            if (regexec(&compiled, x->text, GROUPS, groups, x->when) == 0)
                describe(groups, found);
            regfree(&compiled);
        }
        if (error != x->error || strcmp(found, x->found ? x->found : "nothing") != 0) {
            to_log("%s: %s\n", x->pattern, error ? "an error" : found);
            return 10000 + (int)i;
        }
    }
    for (size_t i = 0; i < COUNT(names); i++)
        if ((fnmatch(names[i].pattern, names[i].name, names[i].flags) == 0) != names[i].matches)
            return 20000 + (int)i;

    regex_t compiled;
    char message[40];

    NEED(regcomp(&compiled, "(a)(b)", REG_EXTENDED | REG_NOSUB) == 0 && compiled.re_nsub == 2);
    NEED(regexec(&compiled, "ab", 0, NULL, 0) == 0 && regexec(&compiled, "ba", 0, NULL, 0) == REG_NOMATCH);
    regfree(&compiled);
    NEED(regerror(REG_EPAREN, NULL, message, sizeof message) == strlen(message) + 1 && strcmp(message, "Missing ')'") == 0);
    NEED(regerror(REG_EPAREN, NULL, message, 4) == 12 && strcmp(message, "Mis") == 0);
    return 0;
}

/* CVE-2026-107891: numbers that overflow while an expression is compiled. They must be an error, and no crash. Most of
 * these run out of memory before. */
static int huge_expressions(void)
{
    static const char *const huge[] = { "(((a{255}){255}){255}){255}", "((a|b*){255,}){255,}", "((((a*){255}){255}){255}){255}" };
    const size_t size = 1024000;
    regex_t compiled;
    char *pattern = malloc(size + 1);

    NEED(pattern);
    memset(pattern, 'a', size);
    pattern[size] = '\0';
    NEED(regcomp(&compiled, pattern, REG_EXTENDED) == REG_ESPACE);
    free(pattern);
    for (size_t i = 0; i < COUNT(huge); i++) {
        int64_t start = now_us();
        char took[16];

        NEED(regcomp(&compiled, huge[i], REG_EXTENDED) == REG_ESPACE);
        snprintf(took, sizeof took, "%d", (int)((now_us() - start) / 1000));
        to_log("refused %s: %s ms\n", huge[i], took);
    }
    /* After them, all the memory is there again. */
    NEED(regcomp(&compiled, "(a{20}){20}", REG_EXTENDED) == 0);
    regfree(&compiled);
    return 0;
}

/* ---- Wide characters ---- */

static int wide_texts(void)
{
    wchar_t text[40], *end, *state;

    NEED(wcscmp(wcscat(wcscpy(text, L"não"), L" é"), L"não é") == 0 && wcslen(text) == 5);
    NEED(wcsncat(text, L"!?", 1) == text && wcscmp(text, L"não é!") == 0 && wcsncmp(text, L"não X", 4) == 0);
    NEED(wcschr(text, L'é') == text + 4 && !wcschr(text, L'x') && wcsrchr(text, L'o') == text + 2);
    NEED(wcsspn(text, L"ãno") == 3 && wcscspn(text, L"é") == 4 && wcspbrk(text, L"é ") == text + 3);
    NEED(wcsstr(L"日本語の語", L"語の") && !wcsstr(L"日本", L"本日") && *wcsstr(L"日本", L"") == L'日');
    NEED(wcscasecmp(L"AÇÃO Ж", L"ação ж") == 0 && wcsncasecmp(L"ÉA", L"éb", 1) == 0 && wcscasecmp(L"a", L"B") < 0);
    NEED(wcscoll(L"a", L"b") < 0 && wcsxfrm(text, L"abc", 40) == 3 && wcscmp(text, L"abc") == 0);
    NEED(wmemcmp(L"a\0é", L"a\0é", 3) == 0 && wmemcmp(L"b", L"a", 1) > 0);
    wcscpy(text, L"012345");
    NEED(wmemmove(text + 1, text, 4) == text + 1 && wcscmp(text, L"001235") == 0);
    NEED(wmemmove(text, text + 1, 4) == text && wcscmp(text, L"012335") == 0);
    wcscpy(text, L",é,,ж");
    NEED(wcscmp(wcstok(text, L",", &state), L"é") == 0 && wcscmp(wcstok(NULL, L",", &state), L"ж") == 0);
    NEED(!wcstok(NULL, L",", &state));

    wchar_t *copy = wcsdup(L"日本語");

    NEED(copy && wcscmp(copy, L"日本語") == 0);
    free(copy);
    NEED(wcpcpy(text, L"ab") == text + 2 && wcpncpy(text, L"ab", 5) == text + 2 && text[4] == 0);

    NEED(wcstol(L" -0x1Fg", &end, 0) == -31 && *end == L'g' && wcstoul(L"777", NULL, 8) == 511);
    NEED(wcstoll(L"-9223372036854775808", NULL, 10) == INT64_MIN && wcstoumax(L"18446744073709551615", NULL, 10) == UINT64_MAX);
    errno = 0;
    NEED(wcstoimax(L"9223372036854775808", NULL, 10) == INT64_MAX && errno == ERANGE && wcstoull(L"9", NULL, 10) == 9);
    NEED(wcstod(L" 1.5e3é", &end) == 1500 && *end == L'é' && wcstof(L"0x1.8p1", NULL) == 3 && (double)wcstold(L"-.25", NULL) == -0.25);
    NEED(wcstod(L"0.1", NULL) == 0.1 && wcstod(L"é", &end) == 0 && *end == L'é');
    errno = 0;
    NEED(wcstod(L"1e999", NULL) > 1e308 && errno == ERANGE);
    return 0;
}

static int kinds(void)
{
    static const wchar_t pairs[][2] = { { L'a', L'A' }, { L'z', L'Z' }, { L'é', L'É' }, { L'ã', L'Ã' }, { L'ÿ', L'Ÿ' },
                                          { L'ω', L'Ω' }, { L'ά', L'Ά' }, { L'ж', L'Ж' }, { L'я', L'Я' }, { L'ё', L'Ё' },
                                          { L'ա', L'Ա' } };
    const wctype_t digit = wctype("digit");

    for (size_t i = 0; i < COUNT(pairs); i++) {
        wint_t small = (wint_t)pairs[i][0], capital = (wint_t)pairs[i][1];

        NEED(towupper(small) == capital && towlower(capital) == small && towlower(small) == small);
        NEED(iswlower(small) && iswupper(capital) && iswalpha(small) && !iswdigit(small) && iswalnum(capital));
    }
    NEED(towupper(L'1') == L'1' && towupper(L'語') == L'語' && towupper(WEOF) == WEOF);
    NEED(iswalpha(L'語') && !iswlower(L'語') && iswpunct(L'「') && !iswalpha(L'「') && iswprint(L'😀'));
    NEED(iswspace(0x3000) && iswspace(L'\n') && !iswspace(0xa0) && iswblank(L'\t') && iswcntrl(0x85) && !iswgraph(L' '));
    NEED(iswxdigit(L'f') && !iswxdigit(L'g') && digit && iswctype(L'5', digit) && !iswctype(L'a', digit) && !wctype("none"));
    NEED(towctrans(L'é', wctrans("toupper")) == L'É' && !wctrans("none"));
    NEED(wcwidth(L'a') == 1 && wcwidth(L'中') == 2 && wcwidth(0x301) == 0 && wcwidth(L'\n') == -1 && wcwidth(0) == 0);
    NEED(wcswidth(L"中文ab", 10) == 6 && wcswidth(L"中文ab", 2) == 4 && wcswidth(L"a\n", 2) == -1);
    return 0;
}

static int wide_formats(void)
{
    wchar_t text[80], word[20], *wide = NULL;
    char narrow[20];
    int number, all;
    long double precise;
    double decimal;
    size_t size;

    NEED(swprintf(text, 80, L"[%5d|%-5ls|%5s|%lc|%c|%.2f|%x]", -42, L"é", "ção", L'語', 'x', 2.345, 255) == 31);
    NEED(wcscmp(text, L"[  -42|é    |  ção|語|x|2.35|ff]") == 0);
    NEED(swprintf(text, 80, L"%2$ls %1$d %%", 7, L"ж") == 5 && wcscmp(text, L"ж 7 %") == 0);
    NEED(swprintf(text, 80, L"%.2ls %Lg %lld", L"日本語", 1.5L, 1LL << 40) == 20 && wcscmp(text, L"日本 1.5 1099511627776") == 0);
    NEED(swprintf(text, 4, L"%d", 1234) == -1 && swprintf(text, 5, L"%d", 1234) == 4);
    errno = 0;
    NEED(swprintf(text, 80, L"%s", "\xff") == -1 && errno == EILSEQ);

    NEED(swscanf(L"12 é語 ção 1.5 0x1f", L"%d %ls %19s %lf %n%Lf", &number, word, narrow, &decimal, &all, &precise) == 5);
    NEED(number == 12 && wcscmp(word, L"é語") == 0 && strcmp(narrow, "ção") == 0 && decimal == 1.5 && all == 14);
    NEED((double)precise == 31);
    NEED(swscanf(L"жжa", L"%l[ж]%lc", word, text) == 2 && wcscmp(word, L"жж") == 0 && text[0] == L'a');
    NEED(swscanf(L"日本", L"%mls", &wide) == 1 && wcscmp(wide, L"日本") == 0);
    free(wide);
    NEED(swscanf(L"x", L"%d", &number) == 0 && swscanf(L"", L"%d", &number) == EOF);

    FILE *memory = open_wmemstream(&wide, &size);

    NEED(memory && fwprintf(memory, L"%d 語", 5) == 3 && fflush(memory) == 0 && size == 3 && wcscmp(wide, L"5 語") == 0);
    for (int i = 0; i < 1000; i++)
        NEED(fputwc(L'é', memory) == L'é');
    NEED(fclose(memory) == 0 && size == 1003 && wide[1002] == L'é' && wide[1003] == 0);
    free(wide);

    struct tm tm = { .tm_year = 127, .tm_mday = 2, .tm_hour = 3, .tm_wday = 6 };

    NEED(wcsftime(text, 80, L"%Y-%m-%d é %A %H:%M", &tm) == 27 && wcscmp(text, L"2027-01-02 é Saturday 03:00") == 0);
    NEED(wcsftime(text, 5, L"%Y-%m", &tm) == 0);
    return 0;
}

static int wide_files(void)
{
    static const char path[] = "/tmp/c-text.txt";
    wchar_t line[40];
    int number;
    FILE *file = fopen(path, "w+");

    NEED(file && fwide(file, 0) == 0 && fputws(L"primeira: ação\n", file) >= 0 && fwide(file, 0) > 0 && fwide(file, -1) > 0);
    NEED(fputwc(L'日', file) == L'日' && putwc(L'\n', file) == L'\n' && fwprintf(file, L"%d %ls\n", 12, L"жук") == 7);
    NEED(fflush(file) == 0 && file_is(path, "primeira: ação\n日\n12 жук\n"));
    rewind(file);
    NEED(fgetws(line, 40, file) == line && wcscmp(line, L"primeira: ação\n") == 0);
    NEED(fgetwc(file) == L'日' && ungetwc(L'é', file) == L'é' && getwc(file) == L'é' && getwc(file) == L'\n');
    NEED(fwscanf(file, L"%d %ls", &number, line) == 2 && number == 12 && wcscmp(line, L"жук") == 0);
    NEED(fgetwc(file) == L'\n' && fgetwc(file) == WEOF && feof(file) && !fgetws(line, 40, file));
    NEED(fclose(file) == 0);
    NEED(make_file(path, "a\xff") && (file = fopen(path, "r")) != NULL);
    errno = 0;
    NEED(fgetwc(file) == L'a' && fgetwc(file) == WEOF && errno == EILSEQ && fclose(file) == 0);
    NEED(make_file(path, "abcdef") && (file = fopen(path, "r")) != NULL);
    NEED(fgetws(line, 4, file) == line && wcscmp(line, L"abc") == 0 && fclose(file) == 0);
    NEED(remove(path) == 0);

    Stream *read, *write;

    /* stdout too: it is a pipe from now on. */
    NEED(b2h_pipe_create(&read, &write) == OK && b2h_process_start("/tmp/c-text.prog", (const char *[]){ "c-text", "o", NULL },
                                                            NULL, write, NULL, &number) == OK);
    NEED(res2h_stream_close(write) == OK && comes(read, "ção 5語\n") && comes_end(read) && end_of(number) == 0);
    return res2h_stream_close(read) == OK ? 0 : __LINE__;
}

static int wide_output(void)
{
    NEED(wprintf(L"%ls %d", L"ção", 5) == 5 && putwchar(L'語') == L'語' && putwchar(L'\n') == L'\n');
    return 0;
}

/* ---- iconv ---- */

/* All of a text, at most `piece` bytes in and out each time: how many bytes came, or -1 with errno. */
static ssize_t convert(const char *to, const char *from, const char *text, size_t size, char *result, size_t room, size_t piece)
{
    iconv_t with = iconv_open(to, from);
    char *in = (char *)text, *out = result;
    size_t give = piece;
    bool works = with != NO_ICONV;

    while (works && size > 0) {
        size_t given = give < size ? give : size, left = given;
        size_t space = room - (size_t)(out - result);
        size_t space_left = space = piece < space ? piece : space;

        works = iconv(with, &in, &left, &out, &space_left) != (size_t)-1 ||
                (errno == EINVAL && given < size) || /* the piece ended inside a character */
                (errno == E2BIG && space_left < space);
        give = left == given ? give + 1 : piece;
        size -= given - left;
    }
    if (with != NO_ICONV)
        iconv_close(with);
    return works ? out - result : -1;
}

static bool is_text(const char *to, const char *from, const char *text, size_t size, const char *right, size_t right_size)
{
    static char result[1000];
    bool good = true;

    /* Of 8 bytes: what ISO-2022-JP writes for one character. */
    for (size_t piece = 1000; good && piece >= 8; piece = piece > 8 ? 8 : 0)
        good = convert(to, from, text, size, result, sizeof result, piece) == (ssize_t)right_size &&
               memcmp(result, right, right_size) == 0;
    return good;
}

/* big5: only the sets of Big5, or only the others. */
static int sets(bool big5)
{
    static char back[1000];
    int of_big5 = 0;

    for (size_t i = 0; i < COUNT(encoded); i++) {
        const Encoded *e = &encoded[i];
        size_t size = strlen(e->text);
        bool is_big5 = strncmp(e->set, "Big5", 4) == 0 || strcmp(e->set, "CP950") == 0;
        bool good = true;

        of_big5 += is_big5;
        if (is_big5 != big5)
            continue;
        if (!is_text("UTF-8", e->set, e->bytes, e->size, e->text, size))
            good = false;
        else if (e->back == SAME)
            good = is_text(e->set, "UTF-8", e->text, size, e->bytes, e->size);
        else if (e->back == READ_ONLY)
            good = (errno = 0, iconv_open(e->set, "UTF-8")) == NO_ICONV && errno == EINVAL;
        else {
            ssize_t got = convert(e->set, "UTF-8", e->text, size, back, sizeof back, 1000);

            good = got > 0 && is_text("UTF-8", e->set, back, (size_t)got, e->text, size);
        }
        if (!good) {
            to_log("%s: %s\n", e->set, strerror(errno));
            return 30000 + (int)i;
        }
    }
    NEED(of_big5 > 0);
    return 0;
}

typedef struct {
    size_t result;
    int error;
    size_t taken, given;
    char out[16];
} Once;

/* One call, with so much room. Nothing may be written outside of it. */
static bool once(iconv_t with, const char *text, size_t size, size_t room, Once *o)
{
    char around[32];
    char *in = (char *)text, *out = around + 8;
    size_t left = size, space = room;

    memset(around, 0x55, sizeof around);
    errno = 0;
    o->result = iconv(with, &in, &left, &out, &space);
    o->error = o->result == (size_t)-1 ? errno : 0;
    o->taken = size - left;
    o->given = room - space;
    if (left > size || space > room || in != text + o->taken || out != around + 8 + o->given)
        return false;
    for (size_t i = 0; i < sizeof around; i++)
        if ((i < 8 || i >= 8 + o->given) && around[i] != 0x55)
            return false;
    memcpy(o->out, around + 8, o->given);
    return true;
}

static int conversions(void)
{
    static const struct {
        const char *to, *from, *text;
        size_t size, room;
        int error;
        size_t result, taken, given;
    } cases[] = {
        /* Cut in the middle of a character. */
        { "UTF-16LE", "UTF-8", "a\xc3", 2, 16, EINVAL, 0, 1, 2 },
        { "UTF-8", "UTF-16LE", "a\0b", 3, 16, EINVAL, 0, 2, 1 },
        { "UTF-8", "UTF-16LE", "a\0\x3d\xd8", 4, 16, EINVAL, 0, 2, 1 },
        { "UTF-8", "EUC-JP", "a\xc6", 2, 16, EINVAL, 0, 1, 1 },
        { "UTF-8", "ISO-2022-JP", "a\x1b$", 3, 16, EINVAL, 0, 1, 1 },
        { "UTF-8", "GB18030", "\x81\x30\x81", 3, 16, EINVAL, 0, 0, 0 },
        /* Wrong bytes. */
        { "UTF-16LE", "UTF-8", "a\xff", 2, 16, EILSEQ, 0, 1, 2 },
        { "UTF-8", "UTF-16LE", "\x00\xdc", 2, 16, EILSEQ, 0, 0, 0 },
        { "UTF-8", "UTF-32LE", "\x00\x00\x11\x00", 4, 16, EILSEQ, 0, 0, 0 },
        { "UTF-8", "ASCII", "a\x80", 2, 16, EILSEQ, 0, 1, 1 },
        { "UTF-8", "Shift_JIS", "\x81\x20", 2, 16, EILSEQ, 0, 0, 0 },
        /* No room: what fits is there. */
        { "UTF-8", "ISO-8859-1", "ab\xe9", 3, 3, E2BIG, 0, 2, 2 },
        { "UTF-16LE", "UTF-8", "abc", 3, 5, E2BIG, 0, 2, 4 },
        { "UTF-16LE", "UTF-8", "\xf0\x9f\x98\x80", 4, 3, E2BIG, 0, 0, 0 },
        { "EUC-JP", "UTF-8", "\xe6\xbc\xa2", 3, 1, E2BIG, 0, 0, 0 },
        /* What the other set lacks is a star, and is counted. */
        { "ASCII", "UTF-8", "a\xc3\xa9z\xe6\xbc\xa2", 7, 16, 0, 2, 7, 4 },
        { "ISO-8859-1", "UTF-8", "\xc3\xa9\xe6\xbc\xa2", 5, 16, 0, 1, 5, 2 },
        /* CVE-2025-26519: these gave numbers from beyond the table, and then wrote before the room. */
        { "UTF-8", "EUC-KR", "\xc8\x41", 2, 16, EILSEQ, 0, 0, 0 },
        { "UTF-8", "EUC-KR", "\xfe\x41", 2, 16, EILSEQ, 0, 0, 0 },
        /* CVE-2026-6042: it took seconds on a slow computer. U+4DB4 or so, of three bytes. */
        { "UTF-8", "GB18030", "\x82\x35\x8f\x33", 4, 16, 0, 0, 4, 3 },
        /* Japanese beyond the table, which musl reads. */
        { "UTF-8", "Shift_JIS", "\xef\xfc", 2, 16, EILSEQ, 0, 0, 0 },
        { "UTF-8", "Shift_JIS", "\x9f\xff", 2, 16, EILSEQ, 0, 0, 0 },
    };
    Once o;

    for (size_t i = 0; i < COUNT(cases); i++) {
        iconv_t with = iconv_open(cases[i].to, cases[i].from);

        NEED(with != NO_ICONV);

        bool stayed = once(with, cases[i].text, cases[i].size, cases[i].room, &o);

        NEED(iconv_close(with) == 0);
        if (!stayed || o.error != cases[i].error || (!o.error && o.result != cases[i].result) ||
            o.taken != cases[i].taken || o.given != cases[i].given)
            return 40000 + (int)i;
    }
    errno = 0;
    NEED(iconv_open("UTF-8", "none") == NO_ICONV && errno == EINVAL);
    NEED(iconv_open("none", "UTF-8") == NO_ICONV && iconv_open("GBK", "UTF-8") == NO_ICONV);

    /* The state stays from one call to the next, and wide characters may be at any address. */
    iconv_t with = iconv_open("WCHAR_T", "ISO-2022-JP");
    char odd[9];
    char *out = odd + 1;
    size_t space = 8;

    NEED(with != NO_ICONV);
    for (const char *piece = "\x1b$B\0\x34\x41\0\0\x3b\x7a\0\0"; *piece; piece += 4) {
        char *in = (char *)piece;
        size_t left = strlen(piece);

        NEED(iconv(with, &in, &left, &out, &space) == 0 && left == 0);
    }
    NEED(space == 0 && memcmp(odd + 1, L"漢字", 8) == 0 && iconv_close(with) == 0);
    return 0;
}

static uint32_t add_to_sum(uint32_t sum, const void *bytes, size_t size)
{
    for (const unsigned char *at = bytes; size > 0; size--)
        sum = (sum ^ *at++) * 16777619u;
    return sum;
}

static bool is_skipped(const Pairs *p, int pair)
{
    for (size_t i = 0; i < COUNT(p->skipped); i++)
        if (p->skipped[i] == pair)
            return true;
    return false;
}

static bool is_within(const int limits[2], int value)
{
    return value >= limits[0] && value <= limits[1];
}

/* Korean beyond KS X 1001, where iconv goes through its table up to 16 times for each character. */
static bool is_slow(const Pairs *p, int first, int second)
{
    return (strcmp(p->set, "EUC-KR") == 0 || strcmp(p->set, "CP949") == 0) && (first < 0xa1 || second < 0xa1);
}

/* Every pair of bytes: what Python makes of them, and never anything outside of the room. quick: of the slow ones only
 * some, and then the sum of CP949 isn't compared. */
static int all_pairs(bool big5, bool quick)
{
    for (size_t i = 0; i < COUNT(pairs); i++) {
        const Pairs *p = &pairs[i];
        const bool some = quick && strcmp(p->set, "CP949") == 0;
        uint32_t sum = 2166136261u;
        int64_t start = now_us();

        if ((strncmp(p->set, "Big5", 4) == 0) != big5)
            continue;

        iconv_t with = iconv_open("UTF-8", p->set);

        NEED(with != NO_ICONV);
        for (int first = 0x80; first <= 0xff; first++)
            for (int second = 0; second <= 0xff; second++) {
                const char bytes[2] = { (char)first, (char)second };
                Once o;

                if (quick && second % 17 != 0 && is_slow(p, first, second))
                    continue;
                if (!once(with, bytes, 2, 8, &o) || (o.error && o.error != EILSEQ && o.error != EINVAL))
                    return 50000 + (int)i;
                if (!o.error && is_within(p->first, first) && is_within(p->second, second) &&
                    !is_skipped(p, first << 8 | second))
                    sum = add_to_sum(add_to_sum(sum, bytes, 2), o.out, o.given);
            }
        NEED(iconv_close(with) == 0);
        if (!some && sum != p->sum)
            return 60000 + (int)i;

        char took[16];

        snprintf(took, sizeof took, "%d", (int)((now_us() - start) / 1000));
        to_log("every pair of %s: %s ms\n", p->set, took);
    }
    return 0;
}

/* The characters of GB18030 with four bytes: all those below U+10000, and some beyond. */
static int four_bytes(void)
{
    iconv_t with = iconv_open("UTF-32LE", "GB18030"), to_utf8 = iconv_open("UTF-8", "GB18030");
    uint32_t sum = 2166136261u;
    Once o;

    NEED(with != NO_ICONV && to_utf8 != NO_ICONV);
    for (int i = 0; i < 189000 + 0x100000 + 5000; i += i < 39420 ? 1 : 997) {
        const char bytes[4] = { (char)(0x81 + i / 12600), (char)(0x30 + i / 1260 % 10), (char)(0x81 + i / 10 % 126),
                                (char)(0x30 + i % 10) };
        uint32_t letter;

        if (i < 39420) {
            NEED(once(to_utf8, bytes, 4, 8, &o) && !o.error);
            sum = add_to_sum(sum, o.out, o.given);
            continue;
        }
        NEED(once(with, bytes, 4, 8, &o));
        memcpy(&letter, o.out, 4);
        if (i < 189000 || i >= 189000 + 0x100000)
            NEED(o.error == EILSEQ && o.given == 0);
        else
            NEED(!o.error && o.given == 4 && letter == 0x10000u + (uint32_t)(i - 189000));
    }
    NEED(sum == FOUR_BYTES && iconv_close(with) == 0 && iconv_close(to_utf8) == 0);
    return 0;
}

/* ---- The tables ---- */

static bool is_missing(const char *set)
{
    iconv_t with = (errno = 0, iconv_open("UTF-8", set));

    return with == NO_ICONV && errno == EINVAL;
}

/* hkscs isn't there. */
static int missing(void)
{
    NEED(is_missing("Big5") && is_missing("Big5-HKSCS"));
    NEED(is_text("UTF-8", "EUC-KR", "\xb0\xa1", 2, "가", 3) && is_missing("CP950"));
    return 0;
}

static int opened;

static void open_japanese(void *wrong)
{
    __atomic_add_fetch(&opened, 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&opened, __ATOMIC_SEQ_CST) < 2)
        nanosleep(&(struct timespec){ .tv_nsec = 1000000 }, NULL);
    if (!is_text("EUC-JP", "UTF-8", "漢字", 6, "\xb4\xc1\xbb\xfa", 4))
        *(bool *)wrong = true;
}

/* Two threads need a table at the same time. Then it waits with the table, beside another program. */
static int together(void)
{
    bool wrong = false;
    int number;
    Stream *log;

    NEED(b2h_thread_start(open_japanese, &wrong, &number) == OK);
    open_japanese(&wrong);
    NEED(b2h_thread_wait(number, SOON) == OK && !wrong);
    NEED(res2h_stream_open("/dev/log", OPEN_WRITE, &log, 0) == OK && send(log, "waiting") && res2h_stream_close(log) == OK);
    nanosleep(&(struct timespec){ .tv_nsec = 500000000 }, NULL);
    NEED(is_text("Shift_JIS", "UTF-8", "漢字", 6, "\x8a\xbf\x8e\x9a", 4));
    return 0;
}

/* ---- Times, in the log ---- */

static int64_t own_memory(void)
{
    char path[40];
    int64_t memory = 0;
    Database *info;

    snprintf(path, sizeof path, "/proc/%d/info", process_own()->number);
    if (res2h_db_open(path, OPEN_READ, &info, NULL, 0) == OK) {
        res2h_db_get_int(info, "memory", &memory);
        res2h_db_close(info);
    }
    return memory;
}

static void log_number(const char *what, int64_t number)
{
    char text[24];

    snprintf(text, sizeof text, "%lld", (long long)number);
    to_log("%s: %s\n", what, text);
}

static int measure(void)
{
    static const struct {
        const char *set, *text;
    } texts[] = { { "ISO-8859-1", "\xe9" }, { "EUC-JP", "\xb4\xc1" }, { "GB18030", "\xba\xba" } };
    static char in[1000], out[3000];
    regex_t compiled;
    int64_t start;

    log_number("bytes of this program, with text.1", own_memory());
    for (size_t i = 0; i < COUNT(texts); i++) {
        const size_t size = strlen(texts[i].text);

        for (size_t at = 0; at < sizeof in; at++)
            in[at] = texts[i].text[at % size];
        start = now_us();
        NEED(convert("UTF-8", texts[i].set, in, sizeof in, out, sizeof out, 3000) > 0);
        log_number("us for 1000 bytes, the first time", now_us() - start);
        start = now_us();
        NEED(convert("UTF-8", texts[i].set, in, sizeof in, out, sizeof out, 3000) > 0);
        log_number(texts[i].set, now_us() - start);
    }

    memset(in, 'x', sizeof in - 1);
    in[sizeof in - 1] = '\0';
    start = now_us();
    NEED(regcomp(&compiled, "[a-c]+(d|e)*[0-9]{2,3}$", REG_EXTENDED) == 0);
    log_number("us of regcomp", now_us() - start);
    start = now_us();
    NEED(regexec(&compiled, in, 0, NULL, 0) == REG_NOMATCH);
    log_number("us of regexec over 999 bytes", now_us() - start);
    regfree(&compiled);
    return 0;
}

int main(int count, char **args)
{
    switch (count > 1 ? args[1][0] : '\0') {
    case 'r': return match();
    case 'h': return huge_expressions();
    case 'w': return wide_texts();
    case 'k': return kinds();
    case 'f': return wide_formats();
    case 'F': return wide_files();
    case 'o': return wide_output();
    case 's': return sets(false);
    case 'c': return conversions();
    case 'p': return all_pairs(false, count > 2 && strcmp(args[2], "quick") == 0);
    case '4': return four_bytes();
    case 'm': return missing();
    case 'b': return sets(true);
    case 'B': return all_pairs(true, false);
    case 't': return together();
    case 'T': return measure();
    default: return 1;
    }
}
