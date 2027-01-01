/* How a program with the C library starts and ends. The first argument is a letter that says what to do. */
#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>

#include "program.h"

#define WRONG 99 /* what it ends with when a function of atexit finds something wrong */
#define FREE_PLACES 32 /* functions that atexit takes without malloc */

static int calls; /* of the functions of atexit, in all */

static void end_wrong(void)
{
    _Exit(WRONG);
}

static void needs_calls(int before)
{
    if (calls++ != before)
        end_wrong();
}

static void call_first(void) { needs_calls(0); }
static void call_second(void) { needs_calls(1); }
static void call_third(void) { needs_calls(2); }
static void call_last(void) { needs_calls(FREE_PLACES - 1); }
static void call_any(void) { calls++; }

/* What is registered while the program is ending is called too, and at once. */
static void register_more(void)
{
    needs_calls(0);
    if (atexit(call_second) != 0)
        end_wrong();
}

/* In the opposite order; then the program still ends with what it gave. */
static int end_in_order(void)
{
    return atexit(call_third) || atexit(call_second) || atexit(call_first) ? WRONG : 7;
}

static int end_with_most(void)
{
    if (atexit(call_last) != 0)
        return WRONG;
    for (int i = 1; i < FREE_PLACES; i++)
        if (atexit(call_any) != 0)
            return WRONG;
    return atexit(end_wrong) != 0 ? 7 : WRONG; /* there is no place for it */
}

static __attribute__((noinline)) void end_inside(void)
{
    exit(6);
}

/* Only the functions of at_quick_exit. */
static void end_quickly(void)
{
    if (atexit(end_wrong) != 0 || at_quick_exit(call_second) != 0 || at_quick_exit(call_first) != 0)
        end_wrong();
    quick_exit(8);
}

static int check_start(int count, char **args, char **env)
{
    const ProcessStart *own = process_own();

    if (count != 2 || args[2] || strcmp(args[0], "c-ends") != 0)
        return 1;
    if (own->args != args || own->env != env || own->arg_count != count)
        return 2;
    return env[0] && strcmp(env[0], "ONE=1") == 0 && env[1] && strcmp(env[1], "TWO=") == 0 && !env[2] ? 0 : 3;
}

/* Its own text, in pieces, while another program does the same: strtok keeps its place in a variable. */
static int split_slowly(char *text)
{
    char letter = text[0];
    int pieces = 1;

    strtok(text, ",");
    LOG("waiting");
    for (const char *piece; (piece = strtok(NULL, ",")); pieces++) {
        if (piece[0] != letter || piece[1] != '\0')
            return WRONG;
        sleep_ms(20);
    }
    return pieces;
}

int main(int count, char **args, char **env)
{
    switch (args[1][0]) {
    case 'r':
        return 7;
    case 'e':
        end_inside();
        return WRONG;
    case 'o':
        return end_in_order();
    case 'm':
        return end_with_most();
    case 'a':
        return atexit(register_more) != 0 ? WRONG : 7;
    case '_':
        atexit(end_wrong);
        at_quick_exit(end_wrong);
        _Exit(5);
    case 'q':
        end_quickly();
        return WRONG;
    case 'v':
        return check_start(count, args, env);
    case 's':
        return split_slowly(args[2]);
    case 'c':
        return (int)strlen(NULL);
    }
    return WRONG;
}
