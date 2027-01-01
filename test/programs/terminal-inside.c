/* What test/user/terminal.py and test/kernel/terminal.c run inside of /rom/bin/terminal. The first argument is a letter
 * that says what it does. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

#define SELF "/tmp/inside"

static void say(const char *text)
{
    res2h_stream_write(b2h_program_output(), text, strlen(text), NULL, FOREVER);
}

/* Those of the pty. */
static Error open_settings(Database **settings)
{
    char path[200];

    snprintf(path, sizeof path, "%s/settings", b2h_pty_own());
    return res2h_db_open(path, OPEN_WRITE, settings, NULL, 0);
}

static Error start_self(const char *letter, int *number)
{
    const char *args[] = { "inside", letter, NULL };

    return b2h_process_start(SELF, args, NULL, NULL, NULL, number);
}

/* So many lines of 64 bytes, as fast as it can. */
static void print_lines(int from, int count)
{
    static char text[64 * 64 + 1];
    size_t size = 0;

    for (int i = from; i < from + count; i++) {
        size += (size_t)snprintf(text + size, 65, "%08d %054d\n", i, i);
        if (size == sizeof text - 1 || i == from + count - 1) {
            res2h_stream_write(b2h_program_output(), text, size, NULL, FOREVER);
            size = 0;
        }
    }
}

/* Each line that it reads, until Ctrl-D, after so many of its own. */
static int read_lines(int printed)
{
    char line[200], text[220];
    size_t got;
    Error e;

    print_lines(0, printed);
    say("reading\n");
    while ((e = res2h_stream_read(b2h_program_input(), line, sizeof line, &got, FOREVER)) == OK) {
        snprintf(text, sizeof text, "<%.*s>\n", (int)(got > 0 && line[got - 1] == '\n' ? got - 1 : got), line);
        say(text);
    }
    return e == ERROR_STREAM_END ? 0 : (int)e;
}

/* The size of the terminal, again at each change, and the variables. */
static int tell_size(void)
{
    Database *settings;
    Stream *changes;
    char text[100];
    int64_t columns, rows;
    const char *term = b2h_program_env("TERM");

    if (open_settings(&settings) != OK || res2h_db_subscribe(settings, "columns", &changes) != OK)
        return 1;
    say(term ? term : "no TERM");
    for (;;) {
        if (res2h_db_get_int(settings, "columns", &columns) != OK || res2h_db_get_int(settings, "rows", &rows) != OK)
            return 2;
        snprintf(text, sizeof text, "\n%dx%d\n", (int)columns, (int)rows);
        say(text);
        if (res2h_stream_read(changes, text, sizeof text, NULL, FOREVER) != OK)
            return 3;
    }
}

/* A child in the foreground, which Ctrl-C ends. */
static int run_child(void)
{
    Database *settings;
    B2hEnd end;
    int child;

    if (open_settings(&settings) != OK || start_self("w", &child) != OK)
        return 1;
    if (res2h_db_set_int(settings, "foreground/-", child) != OK || res2h_flush(HANDLE(settings), NULL) != OK)
        return 2;
    say("in front\n");
    if (b2h_process_wait(child, &end, FOREVER) != OK)
        return 3;
    say(end.how == B2H_STOPPED ? "the child was stopped\n" : "the child ended otherwise\n");
    return 0;
}

/* From now on it reads each key at once, without an echo. */
static bool read_single_keys(void)
{
    Database *settings;

    return open_settings(&settings) == OK && res2h_db_set_bool(settings, "lines", false) == OK &&
           res2h_db_set_bool(settings, "echo", false) == OK && res2h_db_close(settings) == OK;
}

/* Until it reads a q. */
static int print_until_key(void)
{
    char key;

    if (!read_single_keys())
        return 1;
    for (int line = 0;; line += 64) {
        print_lines(line, 64);
        if (res2h_stream_read(b2h_program_input(), &key, 1, NULL, 0) == OK && key == 'q')
            break;
    }
    say("the key came\n");
    return 0;
}

/* Asks for the mouse with these codes, and says all that it gets, with ^ for Escape, until a q. */
static int tell_mouse(const char *codes)
{
    char got[100];
    size_t size;

    if (!read_single_keys())
        return 1;
    say(codes);
    say("ready\n");
    while (res2h_stream_read(b2h_program_input(), got, sizeof got - 1, &size, FOREVER) == OK) {
        got[size] = '\0';
        if (strchr(got, 'q'))
            return 0;
        for (char *c = got; *c; c++)
            if (*c == '\x1b')
                *c = '^';
        say(got);
    }
    return 2;
}

static int ignore_stop(void)
{
    B2hSignal signal;

    if (b2h_signal_read(&signal, 0) != ERROR_TIME_LIMIT)
        return 1;
    say("ignoring\n");
    for (;;)
        b2h_signal_read(&signal, FOREVER);
}

int main(int count, char **args)
{
    int number;

    switch (count < 2 ? 0 : args[1][0]) {
    case 'r':
        return read_lines(count > 2 ? atoi(args[2]) : 0);
    case 's':
        return tell_size();
    case 'f':
        return run_child();
    case 'w':
        for (;;)
            res2h_wait(NULL, 0, FOREVER);
    case 'p': /* lines, and then a last one */
        print_lines(0, atoi(args[2]));
        say("the last one\n");
        return 0;
    case 'k':
        return print_until_key();
    case 'm':
        return tell_mouse(args[2]);
    case 'e': /* the text, and the result */
        say(args[2]);
        return atoi(args[3]);
    case 'c':
        say("before the crash");
        *(volatile int *)8 = 1;
        return 0;
    case 'l': /* leaves one that prints for as long as it can, and ends */
        if (start_self("o", &number) != OK)
            return 1;
        res2h_wait(NULL, 0, 50);
        return 3;
    case 'o':
        while (res2h_stream_write(b2h_program_output(), "more\n", 5, NULL, FOREVER) == OK)
            ;
        return 0;
    case 'i':
        return ignore_stop();
    default:
        return 100;
    }
}
