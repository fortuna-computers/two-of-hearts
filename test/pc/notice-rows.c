/* How the terminal breaks its notice into rows, programs/terminal/notice-rows.c, alone: with the PC's own C library,
 * GCC's checks of memory, and no kernel. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../programs/terminal/notice-rows.h"

static int failures;

/* expected: the rows, with a | after each. */
static void check(const char *text, int width, const char *expected)
{
    size_t left = strlen(text), next;
    char *copy = malloc(left ? left : 1), *from = copy; /* without the zero, so that reading too far is found */
    char rows[400] = "";

    memcpy(copy, text, left);
    for (; left > 0 && strlen(rows) < 200; from += next, left -= next) {
        size_t size = notice_row_size(from, left, width, &next);

        strncat(rows, from, size);
        strcat(rows, "|");
    }
    free(copy);
    if (strcmp(rows, expected) == 0)
        return;
    failures++;
    printf("notice-rows.c: %s in %d: %s, not %s\n", text, width, rows, expected);
}

int main(void)
{
    check("", 5, "");
    check("one two", 20, "one two|");
    check("one two", 7, "one two|");
    check("one two", 6, "one|two|");
    check("one two", 3, "one|two|");
    check("one two three", 7, "one two|three|");
    check("one two three", 8, "one two|three|");
    check("one  two", 4, "one |two|"); /* the space that is left doesn't show */
    check("one  two", 3, "one|two|");
    check("one ", 3, "one|");

    /* A word longer than the row. */
    check("keyboard", 3, "key|boa|rd|");
    check("a keyboard b", 4, "a|keyb|oard|b|");
    check("abc", 1, "a|b|c|");

    /* Characters, and not bytes. */
    check("José é", 6, "José é|");
    check("José é", 5, "José|é|");
    check("éééé", 2, "éé|éé|");
    check("a\xff\xff b", 3, "a\xff\xff|b|"); /* not UTF-8 */

    printf(failures ? "RESULT: failed\n" : "RESULT: ok\n");
    return failures ? 1 : 0;
}
