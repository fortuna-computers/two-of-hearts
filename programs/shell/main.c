/* shell [-c LINE]: reads lines, and runs the programs that they name. Full description: doc/user/shell.md */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"

#define LINE_MOST 65536 /* bytes, with the zero. The arguments of a program have at most 16 KB */

bool is_in_front;

static Error read_byte(char *byte)
{
    Error e;

    /* Most of the time the rest of a line is already there. */
    while ((e = res2h_stream_read(b2h_program_input(), byte, 1, NULL, 0)) == ERROR_TIME_LIMIT)
        if ((e = run_wait_input(NULL, FOREVER)) != OK)
            break;
    return e;
}

/* Reads byte by byte: the rest of the input is for the programs that the line starts. */
static Error read_line(char *line)
{
    size_t size = 0;
    char byte;
    Error e;

    while ((e = read_byte(&byte)) == OK && byte != '\n') {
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

static int say_input_error(Error e)
{
    fprintf(stderr, "shell: the input: %s\n", res2h_error_text(e));
    return RESULT_FAILED;
}

/* Lines that come from a program or a file. */
static int run_input(void)
{
    char *line = malloc(LINE_MOST + 1);
    Error e = line ? OK : ERROR_NO_MEMORY;

    while (e == OK) {
        run_tell_ended();
        e = read_line(line);

        int result = run_line(line); /* also one that the end of the input cuts */

        if (must_exit)
            return result;
    }
    return e == ERROR_STREAM_END ? 0 : say_input_error(e);
}

static int run_typed(void)
{
    const char *line;
    Error e;

    puts("help lists the commands.");
    for (;;) {
        run_tell_ended();
        e = typing_read(&line);
        if (e != OK)
            return e == ERROR_STREAM_END ? 0 : say_input_error(e);

        int result = run_line(line);

        if (must_exit)
            return result;
    }
}

int main(int count, char **args)
{
    is_in_front = count > 2 && strcmp(args[1], COMMAND_IN_FRONT) == 0;
    if (is_in_front || (count > 2 && strcmp(args[1], COMMAND) == 0)) {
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
    return one_line ? run_line(args[2]) : terminal_is_there() ? run_typed() : run_input();
}
