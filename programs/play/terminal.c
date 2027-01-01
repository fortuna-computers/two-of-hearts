/* The terminal, if there is one, the keys and "stop". See play.h. */
#include <stdio.h>
#include <string.h>

#include "base2h/base2h.h"
#include "play.h"
#include "res2h/res2h.h"

#define PATH_SIZE 1024
#define KEYS_MOST 64 /* of one read */

static bool quiet;
static Handle *signals;
static Stream *keys;       /* NULL: no terminal as input, or it is gone */
static Database *settings; /* of the terminal, while they are changed */
static bool lines_before, echo_before;
static KeyReader reader;

static bool shows; /* both the input and the output are a terminal */
static bool line_begun, shown_paused;
static uint32_t shown_second;

/* ---- Beginning and ending ---- */

/* Whether this is the file `name` in the terminal's folder. */
static bool is_in_terminal(Stream *stream, const char *name)
{
    const char *folder = b2h_pty_own();
    char path[PATH_SIZE], wanted[PATH_SIZE];
    Res2hInfo info = { .path = path, .path_size = sizeof path };

    if (!folder || !stream || res2h_info(HANDLE(stream), &info) != OK)
        return false;
    return snprintf(wanted, sizeof wanted, "%s/%s", folder, name) < (int)sizeof wanted && strcmp(path, wanted) == 0;
}

/* Each key at once, and not on the screen. */
static Error change_settings(void)
{
    char path[PATH_SIZE];

    if (snprintf(path, sizeof path, "%s/settings", b2h_pty_own()) >= (int)sizeof path)
        return ERROR_FILE_BAD_NAME;

    Error e = res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_get_bool(settings, "lines", &lines_before);
    if (e == OK)
        e = res2h_db_get_bool(settings, "echo", &echo_before);
    if (e == OK)
        e = res2h_db_set_bool(settings, "lines", false);
    if (e == OK)
        e = res2h_db_set_bool(settings, "echo", false);
    if (e == OK)
        e = res2h_flush(HANDLE(settings), NULL);
    if (e != OK) {
        res2h_db_undo(settings);
        res2h_db_close(settings);
        settings = NULL;
    }
    return e;
}

Error terminal_begin(bool is_quiet)
{
    quiet = is_quiet;

    Error e = b2h_signal_handle(&signals);

    /* A terminal that can't be changed gives no keys, and the files play all the same. */
    if (e == OK && is_in_terminal(b2h_program_input(), "input") && change_settings() == OK) {
        keys = b2h_program_input();
        shows = !quiet && is_in_terminal(b2h_program_output(), "output");
    }
    return e;
}

void terminal_end(void)
{
    if (!settings)
        return;
    res2h_db_set_bool(settings, "lines", lines_before);
    res2h_db_set_bool(settings, "echo", echo_before);
    res2h_db_close(settings); /* if the terminal is gone, nobody needs them */
    settings = NULL;
}

/* ---- Waiting ---- */

static void take_keys(Commands *commands)
{
    char bytes[KEYS_MOST];
    size_t got = 0;
    Error e = res2h_stream_read(keys, bytes, sizeof bytes, &got, 0);

    if (e == OK)
        read_keys(&reader, bytes, got, commands);
    else if (e != ERROR_TIME_LIMIT)
        keys = NULL; /* it would be ready forever */
}

Error terminal_wait(Handle *sound, uint32_t limit_ms, Commands *commands, bool *ready)
{
    B2hSignal signal;
    Wait waits[3] = { { .handle = signals, .wanted = WAIT_READ } };
    int count = 1, of_keys = 0, of_sound = 0;

    *commands = (Commands){ .go = GO_ON };
    *ready = false;
    while (b2h_signal_read(&signal, 0) == OK)
        if (signal.type == B2H_SIGNAL_STOP)
            commands->go = GO_QUIT;
    if (commands->go == GO_QUIT)
        return OK;

    if (keys) {
        of_keys = count;
        waits[count++] = (Wait){ .handle = HANDLE(keys), .wanted = WAIT_READ };
    }
    if (sound) {
        of_sound = count;
        waits[count++] = (Wait){ .handle = sound, .wanted = WAIT_WRITE };
    }

    Error e = res2h_wait(waits, count, limit_ms);

    if (e != OK)
        return e == ERROR_TIME_LIMIT ? OK : e;
    *ready = of_sound && waits[of_sound].ready;
    if (of_keys && waits[of_keys].ready)
        take_keys(commands);
    return OK;
}

/* ---- Writing ---- */

void show_time(uint32_t place, uint32_t length, uint32_t per_second, bool paused)
{
    char now[16], all[16];
    uint32_t second = place / per_second;

    if (!shows || (line_begun && second == shown_second && paused == shown_paused))
        return;
    line_begun = true;
    shown_second = second;
    shown_paused = paused;
    write_time(now, sizeof now, place, per_second);
    write_time(all, sizeof all, length, per_second);
    printf("\r%s / %s%s", now, all, paused ? " [paused]" : "         ");
    fflush(stdout);
}

void end_time(void)
{
    if (line_begun)
        printf("\n");
    fflush(stdout);
    line_begun = false;
}

void show_about(const char *name, const char *about)
{
    if (!quiet)
        printf("%s: %s\n", name, about);
    fflush(stdout);
}

void show_error(const char *name, Error error)
{
    end_time();
    fprintf(stderr, "play: %s: %s\n", name, res2h_error_text(error));
}

void show_no_stream(void)
{
    end_time();
    fprintf(stderr, "play: too many sounds are playing\n");
}

int64_t time_now(void)
{
    int64_t us = 0;

    b2h_clock_uptime(&us);
    return us;
}
