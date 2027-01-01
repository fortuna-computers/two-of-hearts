/* For Andre to try base2h's programs and signals: pauses, continues and stops a child, and joins two with a pipe, telling
 * each step. Its children are itself, so it must stay where it was started from. With the argument "wait" it then waits for a child that never ends, until Ctrl-C or "stop". Also run by
 * test/user/library.py. */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"
#include "say.h"

static char own_path[256];

static void need(Error e, const char *what)
{
    if (e == OK)
        return;
    say("failed: %s: %s\n", what, res2h_error_text(e));
    exit(1);
}

static void find_own_path(void)
{
    char info[40] = "/proc/", digits[12];
    size_t at = sizeof digits - 1;
    Database *db;

    digits[at] = '\0';
    for (int rest = process_own()->number; rest > 0; rest /= 10)
        digits[--at] = (char)('0' + rest % 10);
    strcat(strcat(info, digits + at), "/info");
    need(res2h_db_open(info, OPEN_READ, &db, NULL, 0), "its info");
    need(res2h_db_get_text(db, "path", own_path, sizeof own_path, NULL), "its path");
    res2h_db_close(db);
}

static int start(const char *what, Stream *input, Stream *output)
{
    const char *args[] = { own_path, what, NULL };
    int number;

    need(b2h_process_start(own_path, args, input, output, NULL, &number), "starting a program");
    return number;
}

static void tell_change(int number)
{
    static const char *const changes[] = { "ended", "is paused", "goes on" };
    static const char *const ends[] = { "by itself", "in a crash", "because it was stopped" };
    B2hChange change;

    need(b2h_process_wait_change(number, &change, 5000), "waiting");
    say("program %d %s", number, changes[change.type]);
    if (change.type == B2H_CHILD_ENDED)
        say(" %s, with %d", ends[change.end.how], change.end.result);
    say("\n");
}

static void stop_one(void)
{
    int number = start("sleep", NULL, NULL);

    say("program %d started\n", number);
    need(b2h_process_pause(number), "pausing");
    tell_change(number);
    need(b2h_process_continue(number), "continuing");
    tell_change(number);
    need(b2h_process_stop(number), "stopping");
    tell_change(number);
}

static void join_two(void)
{
    Stream *read, *write;

    need(b2h_pipe_create(&read, &write), "creating a pipe");

    int first = start("write", NULL, write), second = start("read", read, NULL);

    res2h_stream_close(read);
    res2h_stream_close(write);
    tell_change(second);
    tell_change(first);
}

static int copy_input(void)
{
    char text[64];
    size_t got;

    while (res2h_stream_read(b2h_program_input(), text, sizeof text - 1, &got, FOREVER) == OK) {
        text[got] = '\0';
        say("through the pipe: %s\n", text);
    }
    return 0;
}

int main(int count, char **args)
{
    const char *what = count > 1 ? args[1] : "";

    if (strcmp(what, "sleep") == 0)
        return (int)res2h_wait(NULL, 0, FOREVER);
    if (strcmp(what, "write") == 0)
        return (int)res2h_stream_write(b2h_program_output(), "two of hearts", 13, NULL, FOREVER);
    if (strcmp(what, "read") == 0)
        return copy_input();

    find_own_path();
    stop_one();
    join_two();
    if (strcmp(what, "wait") == 0) {
        int number = start("sleep", NULL, NULL);

        say("waiting for program %d: Ctrl-C ends this one\n", number);
        b2h_process_wait(number, NULL, FOREVER);
    }
    say("all done\n");
    return 0;
}
