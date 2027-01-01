/* shell [-c LINE]: reads lines, and runs the programs that they name. Full description: doc/user/shell.md */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"

#define LINE_MOST 65536 /* bytes, with the zero. The arguments of a program have at most 16 KB */

static void show_prompt(void)
{
    printf("%s \x1b[31m\u2665\x1b[0m> ", b2h_program_folder());
    fflush(stdout);
}

/* Reads byte by byte: the rest of the input is for the programs that the line starts. */
static Error read_line(char *line)
{
    size_t size = 0;
    char byte;
    Error e;

    while ((e = run_read_input(&byte)) == OK && byte != '\n') {
        if (byte == '\0')
            byte = '?'; /* or the line would end here, unnoticed */
        if (size < LINE_MOST)
            line[size++] = byte;
    }
    if (size == LINE_MOST) {
        fprintf(stderr, "a line of more than 64 KB isn't run\n");
        size = 0;
    }
    line[size] = '\0';
    return e;
}

static int run_input(void)
{
    char *line = malloc(LINE_MOST + 1);
    Error e = line ? OK : ERROR_NO_MEMORY;
    int result = 0;

    if (run_in_terminal())
        puts("help lists the commands.");
    while (e == OK) {
        run_tell_ended();
        if (run_in_terminal())
            show_prompt();
        e = read_line(line);
        result = run_line(line); /* also one that the end of the input cuts */
        if (must_exit)
            return result;
    }
    if (e == ERROR_STREAM_END) {
        if (run_in_terminal()) /* Ctrl-D shows nothing */
            putchar('\n');
        return 0;
    }
    fprintf(stderr, "shell: the input: %s\n", res2h_error_text(e));
    return RESULT_FAILED;
}

int main(int count, char **args)
{
    /* The shell starts itself so, to run one of its own commands as a program. */
    if (count > 2 && strcmp(args[1], "--command") == 0) {
        const OwnCommand *command = command_find(args[2]);

        return command ? command_run(command, count - 2, args + 2) : RESULT_USAGE;
    }

    bool one_line = count == 3 && strcmp(args[1], "-c") == 0;

    if (count > 1 && !one_line) {
        fprintf(stderr, "usage: shell [-c LINE]\n");
        return RESULT_USAGE;
    }

    Error e = run_begin();

    if (e != OK) {
        fprintf(stderr, "shell: %s\n", res2h_error_text(e));
        return RESULT_FAILED;
    }
    return one_line ? run_line(args[2]) : run_input();
}
