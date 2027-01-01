/* terminal PROGRAM [ARGUMENTS...]: opens a program in a pty, shows what it writes on the monitor and gives it the keys.
 * Full description: doc/user/terminal.md */
#include <stdio.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "screen.h"
#include "terminal/terminal.h"

#define PATH_SIZE 1024
#define PTY_HOLDS 4096 /* bytes, in each way */
#define DRAW_EVERY_US 16000
#define STOP_US 2000000 /* after "stop", before it is ended by force */

static B2hKeyboard *keyboard; /* NULL: it gives no more */
static Handle *signals;
static Terminal *terminal;
static int columns, rows; /* of the terminal */
static char pty[PATH_SIZE]; /* its folder */
static Stream *input, *output; /* of the pty */

static int child;
static B2hEnd child_end;
static bool child_ended;
static int64_t force_at; /* when it is ended by force; 0: nobody asked it to stop */

static bool must_draw;
static int64_t draw_at; /* not before */

/* ---- Errors ---- */

static void log_error_of(const char *what, Error e)
{
    char line[PATH_SIZE + 100];

    snprintf(line, sizeof line, "%s: %s", what, res2h_error_text(e));
    b2h_log(line);
}

/* Returns the program's result. */
static int fail(const char *what, Error e)
{
    fprintf(stderr, "terminal: %s: %s\n", what, res2h_error_text(e));
    log_error_of(what, e);
    return (int)e;
}

static int64_t now_us(void)
{
    int64_t us = 0;

    b2h_clock_uptime(&us);
    return us;
}

/* ---- To the program ---- */

/* What the core sends comes in pieces. A program must not find half of a key. */
static char to_send[256];
static size_t to_send_size;

static void send_now(void)
{
    if (to_send_size > 0)
        res2h_stream_write(input, to_send, to_send_size, NULL, FOREVER); /* never waits for room */
    to_send_size = 0;
}

static void on_send(void *data, const char *bytes, size_t size)
{
    (void)data;
    for (size_t i = 0; i < size; i++) {
        if (to_send_size == sizeof to_send)
            send_now();
        to_send[to_send_size++] = bytes[i];
    }
}

static void take_keys(void)
{
    B2hKeyEvent event;
    Error e;

    /* ERROR_STREAM_LOST needs nothing: each event says by itself what is held. */
    while ((e = b2h_keyboard_read(keyboard, &event, 0)) == OK || e == ERROR_STREAM_LOST)
        if (e == OK) {
            terminal_key(terminal, &event);
            send_now();
        }
    if (e != ERROR_TIME_LIMIT) {
        log_error_of("the keyboard", e);
        b2h_keyboard_close(keyboard);
        keyboard = NULL; /* it would be ready forever */
    }
}

/* ---- From the program ---- */

static void show_text(const char *text, size_t size)
{
    terminal_write(terminal, text, size);
    send_now(); /* the answers to its questions */
    must_draw = true;
}

/* At most PTY_HOLDS bytes, without waiting. Returns how many. */
static size_t take_output(void)
{
    static char text[PTY_HOLDS];
    size_t got = 0;

    if (res2h_stream_read(output, text, sizeof text, &got, 0) != OK)
        return 0;
    show_text(text, got);
    return got;
}

/* What the program had written when it ended is no more than the pty holds. What it left running may go on writing
 * forever. */
static void take_last_output(void)
{
    for (size_t taken = 0, got; taken < PTY_HOLDS && (got = take_output()) > 0;)
        taken += got;
}

static void take_signals(void)
{
    B2hSignal signal;

    while (b2h_signal_read(&signal, 0) == OK) {
        if (signal.type == B2H_SIGNAL_CHILD_ENDED && signal.child.number == child) {
            child_end = signal.child;
            child_ended = true;
        } else if (signal.type == B2H_SIGNAL_STOP) {
            b2h_process_stop(child);
            if (!force_at)
                force_at = now_us() + STOP_US;
        }
    }
}

/* ---- The size ---- */

/* The program hears of it from the pty. */
static Error tell_size(void)
{
    char path[PATH_SIZE + 16];
    Database *settings;

    snprintf(path, sizeof path, "%s/settings", pty);

    Error e = res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_set_int(settings, "columns", columns);
    if (e == OK)
        e = res2h_db_set_int(settings, "rows", rows);

    Error closed = res2h_db_close(settings);

    return e != OK ? e : closed;
}

static void take_size(void)
{
    screen_open_again();
    must_draw = true;
    if (screen_columns == columns && screen_rows == rows)
        return;

    Error e = terminal_resize(terminal, screen_columns, screen_rows);

    if (e == OK) {
        columns = screen_columns;
        rows = screen_rows;
        e = tell_size();
    }
    if (e != OK) /* it goes on with the old one */
        log_error_of("another size", e);
}

/* ---- Running ---- */

/* Starts the program with the pty as its terminal. */
static Error start_program(const char *path, const char **args)
{
    char name[PATH_SIZE + 16];
    Stream *its_input = NULL, *its_output = NULL;
    Error e = b2h_program_set_env("TERMINAL", pty);

    if (e == OK)
        e = b2h_program_set_env("TERM", "xterm-256color");
    snprintf(name, sizeof name, "%s/input", pty);
    if (e == OK)
        e = res2h_stream_open(name, OPEN_WRITE, &input, 0);
    if (e == OK)
        e = res2h_stream_open(name, OPEN_READ, &its_input, 0);
    snprintf(name, sizeof name, "%s/output", pty);
    if (e == OK)
        e = res2h_stream_open(name, OPEN_READ, &output, 0);
    if (e == OK)
        e = res2h_stream_open(name, OPEN_WRITE, &its_output, 0);
    if (e == OK)
        e = b2h_process_start(path, args, its_input, its_output, its_output, &child);
    if (its_input)
        res2h_stream_close(its_input);
    if (its_output)
        res2h_stream_close(its_output);
    return e;
}

static void draw(void)
{
    screen_draw(terminal, columns, rows);
    must_draw = false;
    draw_at = now_us() + DRAW_EVERY_US;
}

static uint32_t ms_until(int64_t time)
{
    int64_t left = time - now_us();

    return left > 0 ? (uint32_t)((left + 999) / 1000) : 0;
}

/* Until something comes, or something has to be done. */
static Error wait_more(void)
{
    Wait waits[4] = {
        { .handle = signals, .wanted = WAIT_READ },
        { .handle = HANDLE(output), .wanted = WAIT_READ },
        { .handle = screen_changes(), .wanted = WAIT_READ },
    };
    int count = 3;
    uint32_t limit = FOREVER;

    if (keyboard)
        waits[count++] = (Wait){ .handle = b2h_keyboard_handle(keyboard), .wanted = WAIT_READ };
    if (must_draw)
        limit = ms_until(draw_at);
    if (force_at && ms_until(force_at) < limit)
        limit = ms_until(force_at);

    Error e = res2h_wait(waits, count, limit);

    if (e == ERROR_TIME_LIMIT)
        return OK;
    if (e != OK)
        return e;
    if (keyboard && waits[3].ready) /* first: Ctrl-C has to come through a long output */
        take_keys();
    if (waits[2].ready)
        take_size();
    if (waits[1].ready)
        take_output();
    return OK;
}

static Error run(void)
{
    for (;;) {
        take_signals();
        if (child_ended)
            return OK;
        if (force_at && now_us() >= force_at) {
            b2h_process_end(child);
            force_at = 0;
        }
        if (must_draw && now_us() >= draw_at)
            draw();

        Error e = wait_more();

        if (e != OK)
            return e;
    }
}

/* How it ended, below its text. Returns the result. */
static int finish(const char *path)
{
    const char *name = strrchr(path, '/') + 1;
    char line[PATH_SIZE + 64];
    TerminalCursor cursor;

    take_last_output();
    if (child_end.how != B2H_FINISHED) {
        terminal_cursor(terminal, &cursor);
        snprintf(line, sizeof line, "\x1b[0m%s%s %s\r\n", cursor.column > 0 ? "\r\n" : "", name,
                 child_end.how == B2H_CRASHED ? "crashed, the log says why" : "was stopped");
        show_text(line, strlen(line));
    }
    draw();
    return child_end.how == B2H_FINISHED ? child_end.result : 1;
}

int main(int count, char **args)
{
    char path[PATH_SIZE];

    if (count < 2) {
        fprintf(stderr, "usage: terminal PROGRAM [ARGUMENTS...]\n");
        return 2;
    }

    Error e = b2h_program_full_path(args[1], path, sizeof path);

    if (e != OK)
        return fail(args[1], e);
    if ((e = b2h_signal_handle(&signals)) != OK)
        return fail("signals", e);
    if ((e = b2h_keyboard_open(&keyboard)) != OK)
        return fail("the keyboard", e);
    if ((e = screen_open()) != OK)
        return fail("the screen", e);
    columns = screen_columns;
    rows = screen_rows;
    e = terminal_create(columns, rows, on_send, NULL, &terminal);
    if (e == OK)
        e = b2h_pty_create(columns, rows, pty, sizeof pty);
    if (e != OK)
        return fail("the terminal", e);
    if ((e = start_program(path, (const char **)args + 1)) != OK)
        return fail(path, e);

    /* Only now, so that a program that can't start leaves the screen as it was. */
    draw();
    screen_show();
    if ((e = run()) != OK)
        return fail("waiting", e);
    return finish(path);
}
