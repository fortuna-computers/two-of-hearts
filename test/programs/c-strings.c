/* The functions of string.h, strings.h and ctype.h, and strerror, from the C library. Ends with 0, or with the line of
 * what was wrong. */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

#define MOST 64 /* bytes of a copy: longer than what is copied in groups of words */
#define SPACE (MOST + 32)

static unsigned char from[SPACE], to[SPACE];

static void fill(void)
{
    for (int i = 0; i < SPACE; i++) {
        from[i] = (unsigned char)(i + 1);
        to[i] = 0xee;
    }
}

/* Whether `to` has these bytes of `from` at this place, and nothing else has changed. */
static int is_copied(size_t at, size_t start, size_t size)
{
    for (size_t i = 0; i < SPACE; i++)
        if (to[i] != (i >= at && i < at + size ? from[start + i - at] : 0xee))
            return 0;
    return 1;
}

/* Each alignment of both sides, in sizes around those of a word. */
static int check_copies(void)
{
    for (size_t at = 0; at < 8; at++)
        for (size_t start = 0; start < 8; start++)
            for (size_t size = 0; size <= MOST; size++) {
                fill();
                NEED(memcpy(to + at, from + start, size) == to + at);
                NEED(is_copied(at, start, size));
                fill();
                NEED(memmove(to + at, from + start, size) == to + at);
                NEED(is_copied(at, start, size));
            }
    fill();
    NEED(mempcpy(to + 1, from, 5) == to + 6 && is_copied(1, 0, 5));
    return 0;
}

/* Inside one piece of memory, forwards and backwards. */
static int check_overlaps(void)
{
    for (size_t at = 0; at < 20; at++)
        for (size_t start = 0; start < 20; start++)
            for (size_t size = 0; size <= MOST; size += 7) {
                fill();
                NEED(memmove(from + at, from + start, size) == from + at);
                for (size_t i = 0; i < SPACE; i++) {
                    size_t old = i >= at && i < at + size ? start + i - at : i;

                    NEED(from[i] == (unsigned char)(old + 1));
                }
            }
    return 0;
}

static int check_memory(void)
{
    for (size_t at = 0; at < 8; at++)
        for (size_t size = 0; size <= MOST; size++) {
            memset(to, 0xee, sizeof to);
            NEED(memset(to + at, 0x1a5, size) == to + at); /* only the low byte */
            for (size_t i = 0; i < SPACE; i++)
                NEED(to[i] == (i >= at && i < at + size ? 0xa5 : 0xee));
        }

    NEED(memcmp("abc", "abd", 3) < 0 && memcmp("abd", "abc", 3) > 0 && memcmp("abc", "abd", 2) == 0);
    NEED(memcmp("\x80", "\x7f", 1) > 0); /* bytes have no sign */
    NEED(memcmp("a", "b", 0) == 0 && bcmp("a\0b", "a\0b", 3) == 0);

    fill();
    for (size_t i = 0; i < SPACE; i++) {
        NEED(memchr(from, from[i], SPACE) == from + i);
        NEED(memrchr(from, from[i], SPACE) == from + i);
        NEED(memchr(from, from[i], i) == NULL); /* it is just after the end */
    }
    NEED(memchr(from, 1, 0) == NULL && memrchr("abca", 'a', 4) != NULL);

    fill();
    NEED(memccpy(to, "one,two", ',', 7) == to + 4 && memcmp(to, "one,\xee", 5) == 0);
    NEED(memccpy(to, "one", ',', 3) == NULL);

    NEED(memmem("a\0bcd", 5, "\0bc", 3) != NULL && memmem("abc", 3, "abcd", 4) == NULL);
    const char *text = "abc";
    NEED(memmem(text, 3, "", 0) == text);

    char pairs[] = "abcdef", swapped[] = "......";
    swab(pairs, swapped, 5); /* the last one alone isn't moved */
    NEED(strcmp(swapped, "badc..") == 0);

    bcopy(pairs, pairs + 1, 5);
    NEED(strcmp(pairs, "aabcde") == 0);
    bzero(pairs, 2);
    explicit_bzero(pairs + 2, 1);
    NEED(memcmp(pairs, "\0\0\0cde", 7) == 0);
    return 0;
}

static int check_lengths(void)
{
    static char text[SPACE];

    for (size_t at = 0; at < 8; at++)
        for (size_t size = 0; size <= MOST; size++) {
            memset(text, 'x', sizeof text);
            text[at + size] = '\0';
            NEED(strlen(text + at) == size && strnlen(text + at, SPACE - at) == size);
            NEED(strnlen(text + at, size / 2) == size / 2);
            NEED(strchr(text + at, '\0') == text + at + size);
            NEED(strchrnul(text + at, 'y') == text + at + size && strchr(text + at, 'y') == NULL);
        }
    return 0;
}

static int check_text_copies(void)
{
    static char copy[SPACE];

    for (size_t at = 0; at < 8; at++)
        for (size_t size = 0; size <= 20; size++) {
            static char text[SPACE];

            memset(text, 0, sizeof text);
            memset(text + at, 'x', size);
            memset(copy, '#', sizeof copy);
            NEED(strcpy(copy + 3, text + at) == copy + 3);
            NEED(strlen(copy + 3) == size && copy[2] == '#' && copy[3 + size + 1] == '#');
        }

    memset(copy, '#', sizeof copy);
    NEED(stpcpy(copy, "abc") == copy + 3 && strcmp(copy, "abc") == 0 && copy[4] == '#');
    NEED(strcat(copy, "") == copy && strcmp(strcat(copy, "de"), "abcde") == 0);
    NEED(strcmp(strncat(copy, "fghi", 2), "abcdefg") == 0 && strcmp(strncat(copy, "x", 0), "abcdefg") == 0);

    memset(copy, '#', sizeof copy);
    strncpy(copy, "abc", 6); /* the rest is zeros */
    NEED(memcmp(copy, "abc\0\0\0#", 7) == 0);
    strncpy(copy, "xyz", 2); /* no zero at the end */
    NEED(memcmp(copy, "xyc", 4) == 0);
    NEED(stpncpy(copy, "ab", 5) == copy + 2 && stpncpy(copy, "abcdef", 3) == copy + 3);

    memset(copy, '#', sizeof copy);
    NEED(strlcpy(copy, "abcdef", 4) == 6 && memcmp(copy, "abc\0#", 5) == 0); /* cut */
    NEED(strlcpy(copy, "ab", 4) == 2 && strcmp(copy, "ab") == 0);
    NEED(strlcpy(copy, "xyz", 0) == 3 && strcmp(copy, "ab") == 0);
    NEED(strlcat(copy, "cdef", 5) == 6 && strcmp(copy, "abcd") == 0); /* cut */
    NEED(strlcat(copy, "x", 2) == 3 && strcmp(copy, "abcd") == 0);
    return 0;
}

static int check_comparing(void)
{
    NEED(strcmp("", "") == 0 && strcmp("", "a") < 0 && strcmp("a", "") > 0);
    NEED(strcmp("ab", "abc") < 0 && strcmp("\xc3", "z") > 0);
    NEED(strncmp("abc", "abd", 2) == 0 && strncmp("abc", "abd", 3) < 0 && strncmp("a", "b", 0) == 0);
    NEED(strncmp("a\0b", "a\0c", 3) == 0);
    NEED(strcasecmp("HeLLo", "hEllO") == 0 && strcasecmp("a", "B") < 0 && strcasecmp("[", "{") != 0);
    NEED(strncasecmp("ABx", "aby", 2) == 0 && strncasecmp("ABx", "aby", 3) < 0);
    NEED(strverscmp("file9", "file10") < 0 && strverscmp("a", "a") == 0 && strverscmp("1.01", "1.1") < 0);
    return 0;
}

/* Where `part` is in text, or -1. */
static long place_of(const char *text, const char *part)
{
    const char *found = strstr(text, part);

    return found ? found - text : -1;
}

static int check_searching(void)
{
    static char text[] = "a,b;;c";
    char list[] = " one  two ", fields[] = "a,,b";
    char *rest, *next = fields;

    NEED(strchr(text, ',') == text + 1 && index(text, 'b') == text + 2);
    NEED(strrchr(text, ';') == text + 4 && rindex(text, 'x') == NULL && strrchr(text, '\0') == text + 6);
    NEED(strspn("aabbc", "ab") == 4 && strspn("abc", "") == 0 && strspn("aaa", "a") == 3);
    NEED(strcspn("aabbc", "cb") == 2 && strcspn("abc", "") == 3 && strcspn("", "a") == 0);
    NEED(strpbrk(text, ";,") == text + 1 && strpbrk(text, "xyz") == NULL);

    /* Each length of what is looked for has a way of its own, up to 4 and above. */
    NEED(place_of("abc", "") == 0 && place_of("", "") == 0 && place_of("", "a") == -1);
    NEED(place_of("xxab", "ab") == 2 && place_of("aaab", "aab") == 1 && place_of("abcabcd", "abcd") == 3);
    NEED(place_of("the cat sat on the mat", "the mat") == 15 && place_of("aaaaaaaaaab", "aaaaab") == 5);
    NEED(place_of("the cat sat on the mat", "the map") == -1 && place_of("abc", "abcd") == -1);
    NEED(strcasestr("The Cat", "cAT") != NULL && strcasestr("The Cat", "dog") == NULL);

    NEED(strcmp(strtok_r(list, " ", &rest), "one") == 0 && strcmp(strtok_r(NULL, " ", &rest), "two") == 0);
    NEED(strtok_r(NULL, " ", &rest) == NULL && strtok_r(NULL, " ", &rest) == NULL);
    char none[] = "  ";
    NEED(strtok_r(none, " ", &rest) == NULL);
    NEED(strcmp(strtok(text, ",;"), "a") == 0 && strcmp(strtok(NULL, ";"), "b") == 0);
    NEED(strcmp(strtok(NULL, ";"), "c") == 0 && strtok(NULL, ";") == NULL);
    NEED(strcmp(strsep(&next, ","), "a") == 0 && strcmp(strsep(&next, ","), "") == 0); /* empty ones too */
    NEED(strcmp(strsep(&next, ","), "b") == 0 && next == NULL && strsep(&next, ",") == NULL);
    return 0;
}

/* Whether the function says yes to these characters, and to nothing else from -1, EOF, to 255. */
static int says_yes_to(int (*is)(int), const char *characters)
{
    for (int c = -1; c <= 255; c++)
        if (!is(c) != !(c > 0 && strchr(characters, c)))
            return 0;
    return 1;
}

#define DIGITS "0123456789"
#define SMALL "abcdefghijklmnopqrstuvwxyz"
#define CAPITALS "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
#define SIGNS "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~"

static int check_characters(void)
{
    NEED(says_yes_to(isdigit, DIGITS) && says_yes_to(isxdigit, DIGITS "abcdefABCDEF"));
    NEED(says_yes_to(islower, SMALL) && says_yes_to(isupper, CAPITALS) && says_yes_to(isalpha, SMALL CAPITALS));
    NEED(says_yes_to(isalnum, SMALL CAPITALS DIGITS) && says_yes_to(ispunct, SIGNS));
    NEED(says_yes_to(isgraph, SMALL CAPITALS DIGITS SIGNS) && says_yes_to(isprint, SMALL CAPITALS DIGITS SIGNS " "));
    NEED(says_yes_to(isspace, " \t\n\v\f\r") && says_yes_to(isblank, " \t"));
    for (int c = -1; c <= 255; c++) {
        const char *small = c > 0 ? strchr(SMALL, c) : NULL, *capital = c > 0 ? strchr(CAPITALS, c) : NULL;

        NEED(!iscntrl(c) == !((c >= 0 && c < 32) || c == 127));
        NEED(!isascii(c) == !(c >= 0 && c < 128));
        NEED(toupper(c) == (small ? CAPITALS[small - SMALL] : c));
        NEED(tolower(c) == (capital ? SMALL[capital - CAPITALS] : c));
    }
    NEED(toascii(0xc1) == 'A');
    NEED(MB_CUR_MAX == 4); /* always UTF-8 */
    return 0;
}

static int check_errors(void)
{
    char text[32];

    NEED(strcmp(strerror(ENOENT), "No such file or directory") == 0);
    NEED(strcmp(strerror(0), "No error information") == 0);
    NEED(strcmp(strerror(12345), strerror(0)) == 0 && strcmp(strerror(-1), strerror(0)) == 0);
    NEED(strcmp(strerror(INT_MIN), strerror(0)) == 0);
    NEED(strcmp(strsignal(SIGSEGV), "Segmentation fault") == 0 && strcmp(strsignal(999), "Unknown signal") == 0);
    (void)strerror_r(ENOENT, text, sizeof text);
    NEED(strcmp(text, "No such file or directory") == 0);
    (void)strerror_r(ENOENT, text, 8);
    NEED(strcmp(text, "No such") == 0);
    NEED(errno == 0);
    errno = EDOM;
    NEED(errno == EDOM);
    return 0;
}

int main(void)
{
    int (*const checks[])(void) = { check_copies, check_overlaps, check_memory, check_lengths, check_text_copies,
                                    check_comparing, check_searching, check_characters, check_errors };

    for (size_t i = 0; i < sizeof checks / sizeof checks[0]; i++) {
        int line = checks[i]();

        if (line != 0)
            return line;
    }
    return 0;
}
