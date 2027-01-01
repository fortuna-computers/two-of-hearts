/* For the programs that start library-child.c: library-process.c and library-on-signal.c. */
#ifndef LIBRARY_CHILDREN_H
#define LIBRARY_CHILDREN_H

#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

#define CHILD "/tmp/library-child.prog"
#define NOBODY 1000000 /* no program has this number: one that has just ended may still be in /proc */
#define SOON 20000 /* a limit that only an error reaches */

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static inline int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static inline char *write_number(char *text, int number)
{
    char digits[12];
    size_t at = sizeof digits - 1;

    digits[at] = '\0';
    do
        digits[--at] = (char)('0' + number % 10);
    while ((number /= 10) > 0);
    return strcpy(text, digits + at);
}

static inline Error start_with(const char *letter, const char *more, const char *text, Stream *in, Stream *out,
                               int *number)
{
    const char *args[] = { "library-child", letter, more, text, NULL };

    return b2h_process_start(CHILD, args, in, out, NULL, number);
}

static inline Error start(const char *letter, const char *more, int *number)
{
    return start_with(letter, more, NULL, NULL, NULL, number);
}

/* With the kernel's call, so the library isn't told. */
static inline Error start_untold(const char *letter, const char *more, int *number)
{
    const char *args[] = { "library-child", letter, more, NULL };
    const ProcessDescription program = { .path = CHILD, .args = args };

    return process_start(&program, number);
}

static inline bool ended(int number, B2hEndHow how, int result)
{
    B2hEnd end;

    return b2h_process_wait(number, &end, SOON) == OK && end.number == number && end.how == how &&
           end.result == result;
}

#endif
