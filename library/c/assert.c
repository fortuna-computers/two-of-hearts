/* What assert calls when its condition is false. Without malloc: the memory may be what is wrong. In res2h.1, so that a
 * program needs no core.1 for it. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "../res2h/res2h.h"

enum {
    LINE_SIZE = 256, /* with the end of the line */
    LIMIT_MS = 1000, /* who reads the errors may be stuck */
};

/* What fits, and the end of the line always does. */
static size_t add(char *line, size_t at, const char *text)
{
    size_t length = strnlen(text, LINE_SIZE - 1 - at);

    memcpy(line + at, text, length);
    return at + length;
}

static const char *number_text(unsigned number, char text[static 12])
{
    char *at = text + 11;

    *at = '\0';
    do
        *--at = (char)('0' + number % 10);
    while ((number /= 10) != 0);
    return at;
}

_Noreturn void __assert_fail(const char *expression, const char *file, int line_number, const char *function)
{
    char line[LINE_SIZE], number[12];
    const char *parts[] = { "Assertion failed: ", expression, " (", file, ": ", function, ": ",
                            number_text((unsigned)line_number, number), ")" };
    size_t size = 0;
    Stream *error;

    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++)
        size = add(line, size, parts[i]);
    line[size++] = '\n';
    if (res2h_get_inherited_stream("error", &error) == OK)
        res2h_stream_write(error, line, size, NULL, LIMIT_MS);
    abort();
}
