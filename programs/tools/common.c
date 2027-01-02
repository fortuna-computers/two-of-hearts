/* What our own small tools share. Each has only what it uses. */
#include "common.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

int show_usage(void)
{
    fprintf(stderr, "usage: %s\n", tool_usage);
    return RESULT_USAGE;
}

int fail_because(const char *what, const char *why)
{
    fflush(stdout); /* in a terminal, the lines before it come first */
    fprintf(stderr, "%s: %s: %s\n", tool_name, *what ? what : "\"\"", why);
    return RESULT_FAILED;
}

int fail(const char *what, Error why)
{
    return fail_because(what, res2h_error_text(why));
}

int first_argument(int count, char **args)
{
    if (count < 2 || args[1][0] != '-' || !args[1][1])
        return 1;
    return strcmp(args[1], "--") == 0 ? 2 : 0;
}

bool full_path(const char *word, char full[PATH_SIZE])
{
    Error e = b2h_program_full_path(word, full, PATH_SIZE);

    if (e != OK)
        fail(word, e);
    return e == OK;
}

int finish(int result)
{
    if (fflush(stdout) == 0 && !ferror(stdout))
        return result;
    if (errno != EPIPE) /* who read it had enough */
        fail_because("the output", strerror(errno));
    return RESULT_FAILED;
}

void write_size(char text[SIZE_TEXT], uint64_t bytes)
{
    static const char units[] = "KMGTPE";
    uint64_t unit = 1024;
    int i = 0;

    if (bytes < 1024) {
        snprintf(text, SIZE_TEXT, "%d", (int)bytes);
        return;
    }
    /* Rounded, 1023.9K is 1024K, which is 1.0M. */
    while (units[i + 1] && (bytes + unit / 2) / unit >= 1024) {
        unit *= 1024;
        i++;
    }

    unsigned whole = (unsigned)(bytes / unit);
    unsigned tenths = (unsigned)(((bytes % unit) / (unit / 1024) * 10 + 512) / 1024);

    if (whole * 10 + tenths < 100)
        snprintf(text, SIZE_TEXT, "%u.%u%c", whole + tenths / 10, tenths % 10, units[i]);
    else
        snprintf(text, SIZE_TEXT, "%u%c", (unsigned)((bytes + unit / 2) / unit), units[i]);
}
