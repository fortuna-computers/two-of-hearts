/* Saying what failed, in the tests of soundfiles.1. */
#ifndef SOUNDFILES_NEED_H
#define SOUNDFILES_NEED_H

#include "program.h"

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

/* As NEED, in a function that returns the line of another's failure. */
#define PASS(call)          \
    do {                    \
        int line = (call);  \
                            \
        if (line)           \
            return line;    \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

#endif
