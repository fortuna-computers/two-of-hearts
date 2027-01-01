/* What test/user/shell.py runs in /rom/bin/shell. The first argument is a word that says what it does. */
#define _GNU_SOURCE /* clock_gettime */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

static void say(const char *text)
{
    res2h_stream_write(b2h_program_output(), text, strlen(text), NULL, FOREVER);
}

static int show_arguments(int count, char **args)
{
    for (int i = 2; i < count; i++)
        printf("<%s>", args[i]);
    printf("\n");
    return 0;
}

/* At most so many bytes: then it ends, and who writes has no reader. */
static int copy(long most)
{
    static char data[4096];
    size_t got;
    Error e = OK;

    while (e == OK && most > 0) {
        e = res2h_stream_read(b2h_program_input(), data, most < (long)sizeof data ? (size_t)most : sizeof data, &got, FOREVER);
        if (e == OK) {
            e = res2h_stream_write(b2h_program_output(), data, got, NULL, FOREVER);
            most -= (long)got;
        }
    }
    return e == ERROR_STREAM_END ? 0 : (int)e;
}

static int print_forever(void)
{
    Error e;

    while ((e = res2h_stream_write(b2h_program_output(), "more\n", 5, NULL, FOREVER)) == OK)
        ;
    return (int)e;
}

static int ignore_stop(void)
{
    B2hSignal signal;

    b2h_signal_read(&signal, 0);
    say("ignoring\n");
    while (b2h_signal_read(&signal, FOREVER) != OK || signal.type != B2H_SIGNAL_STOP)
        ;
    say("a stop came\n");
    return 5;
}

static int never_stop(void)
{
    B2hSignal signal;

    b2h_signal_read(&signal, 0);
    say("deaf\n");
    while (b2h_signal_read(&signal, FOREVER) != ERROR_BAD_REQUEST) /* never */
        ;
    return 1;
}

/* All that a shell has to put back, and then a crash. */
static int spoil_terminal(void)
{
    char path[200];
    Database *settings;

    snprintf(path, sizeof path, "%s/settings", b2h_pty_own());
    if (res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0) != OK)
        return 1;
    res2h_db_set_bool(settings, "lines", false);
    res2h_db_set_bool(settings, "echo", false);
    res2h_db_set_bool(settings, "ctrl_c_as_key", true);
    res2h_db_set_bool(settings, "newlines", false);
    if (res2h_db_close(settings) != OK)
        return 2;
    *(volatile int *)8 = 1;
    return 0;
}

static long now_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* Takes nearly all of the CPU, above the others, so that they are slow: 1 ms in 50 is left to them. */
static int spin(void)
{
    const char *shared = b2h_process_shared(); /* /proc/12/shared */
    char path[200];
    Database *settings;

    snprintf(path, sizeof path, "%.*s/settings", (int)(strrchr(shared, '/') - shared), shared);
    if (res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0) != OK)
        return 1;
    res2h_db_set_text(settings, "priority", "high");
    if (res2h_db_close(settings) != OK)
        return 2;
    say("spinning\n");
    for (;;) {
        for (long end = now_ms() + 49; now_ms() < end;)
            ;
        res2h_wait(NULL, 0, 1);
    }
}

int main(int count, char **args)
{
    const char *what = count > 1 ? args[1] : "";

    if (strcmp(what, "arguments") == 0)
        return show_arguments(count, args);
    if (strcmp(what, "copy") == 0)
        return copy(count > 2 ? atol(args[2]) : 1L << 30);
    if (strcmp(what, "result") == 0)
        return atoi(args[2]);
    if (strcmp(what, "error") == 0)
        return fprintf(stderr, "in error\n") < 0;
    if (strcmp(what, "crash") == 0)
        *(volatile int *)8 = 1;
    if (strcmp(what, "print") == 0)
        return print_forever();
    if (strcmp(what, "ignore") == 0)
        return ignore_stop();
    if (strcmp(what, "deaf") == 0)
        return never_stop();
    if (strcmp(what, "spoil") == 0)
        return spoil_terminal();
    if (strcmp(what, "spin") == 0) /* takes what CPU it can, so that others are slow */
        return spin();
    if (strcmp(what, "wait") == 0) {
        say("waiting\n");
        res2h_wait(NULL, 0, FOREVER);
    }
    return 100;
}
