/* cd, echo, env, exit and help. What they do: doc/user/shell.md */
#define _GNU_SOURCE /* environ */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"

bool must_exit;

static int fail(const char *command, const char *what, const char *why)
{
    fprintf(stderr, "%s: %s: %s\n", command, what, why);
    return RESULT_FAILED;
}

int command_cd(int count, char **args)
{
    const char *home = b2h_program_env("HOME");
    const char *path = count > 1 ? args[1] : home && *home ? home : "/";

    if (count > 2)
        return command_usage("cd");

    Error e = b2h_program_set_folder(path);

    return e == OK ? 0 : fail("cd", path, res2h_error_text(e));
}

int command_echo(int count, char **args)
{
    for (int i = 1; i < count; i++)
        printf("%s%s", args[i], i < count - 1 ? " " : "");
    putchar('\n');
    return 0;
}

static int compare(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static int show_env(void)
{
    size_t count = 0;

    while (environ && environ[count])
        count++;
    if (count == 0)
        return 0;

    char **sorted = malloc(count * sizeof *sorted);

    if (!sorted)
        return fail("env", "the list", res2h_error_text(ERROR_NO_MEMORY));
    memcpy(sorted, environ, count * sizeof *sorted);
    qsort(sorted, count, sizeof *sorted, compare);
    for (size_t i = 0; i < count; i++)
        puts(sorted[i]);
    free(sorted);
    return 0;
}

int command_env(int count, char **args)
{
    bool removes = count > 1 && strcmp(args[1], "-d") == 0;

    if (count > 3 || (removes && count != 3))
        return command_usage("env");
    if (count == 1)
        return show_env();
    if (count == 2) {
        const char *value = b2h_program_env(args[1]);

        if (!value)
            return fail("env", args[1], "no such variable");
        puts(value);
        return 0;
    }

    const char *name = removes ? args[2] : args[1];
    Error e = b2h_program_set_env(name, removes ? NULL : args[2]);

    return e == OK ? 0 : fail("env", name, e == ERROR_BAD_REQUEST ? "not a name for a variable" : res2h_error_text(e));
}

int command_exit(int count, char **args)
{
    long result = 0;

    if (count > 1) {
        char *end;

        result = strtol(args[1], &end, 10);
        if (count > 2 || end == args[1] || *end || result < INT_MIN || result > INT_MAX)
            return command_usage("exit");
    }
    must_exit = true;
    return (int)result;
}

int command_help(int count, char **args)
{
    const OwnCommand *command;

    if (count > 2)
        return command_usage("help");
    if (count == 2) {
        command = command_find(args[1]);
        if (!command)
            return fail("help", args[1], "no such command");
        printf("%s %s\n%s\n", command->name, command->usage, command->help);
        return 0;
    }
    for (int i = 0; (command = command_at(i)); i++)
        printf("%-8s %s\n", command->name, command->help);
    printf("Anything else is a program, looked for in the folders of PATH.\n");
    return 0;
}
