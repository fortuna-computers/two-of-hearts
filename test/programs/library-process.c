/* base2h, starting programs and signals, by a program that uses the library: test/kernel/library-process.c starts it.
 * The first argument is a letter that says which, the second how many times. Returns 0, or the line of the first thing
 * that wasn't as it should, which it also logs. */
#include <stdlib.h>
#include <string.h>

#include "library-children.h"

static bool reads(Stream *stream, const char *text)
{
    char found[64];
    size_t size = 0, got;

    while (size < strlen(text) &&
           res2h_stream_read(stream, found + size, sizeof found - size, &got, SOON) == OK)
        size += got;
    return size == strlen(text) && memcmp(found, text, size) == 0;
}

/* ---- How they end ---- */

static int ends(void)
{
    B2hEnd end;
    int a, b;

    NEED(b2h_process_wait(0, NULL, 0) == ERROR_NOT_FOUND && b2h_process_wait(5, NULL, FOREVER) == ERROR_NOT_FOUND);
    NEED(start("r", "0", &a) == OK && ended(a, B2H_FINISHED, 0));
    NEED(b2h_process_wait(a, NULL, FOREVER) == ERROR_NOT_FOUND);
    NEED(start("r", "300", &a) == OK && ended(a, B2H_FINISHED, 300));
    NEED(start("r", "-2147483648", &a) == OK && ended(a, B2H_FINISHED, -2147483647 - 1));
    NEED(start("x", NULL, &a) == OK && ended(a, B2H_CRASHED, 0));
    NEED(b2h_process_start(CHILD, NULL, NULL, NULL, NULL, &a) == OK && ended(a, B2H_FINISHED, 42));

    NEED(start("w", NULL, &a) == OK && b2h_process_wait(a, NULL, 0) == ERROR_TIME_LIMIT);
    NEED(b2h_process_wait(a, NULL, 30) == ERROR_TIME_LIMIT && b2h_process_wait(0, NULL, 1) == ERROR_TIME_LIMIT);
    NEED(b2h_process_stop(a) == OK && ended(a, B2H_STOPPED, 0));
    NEED(b2h_process_stop(NOBODY) == ERROR_FILE_NOT_FOUND && b2h_process_end(NOBODY) == ERROR_FILE_NOT_FOUND);
    NEED(b2h_process_pause(NOBODY) == ERROR_FILE_NOT_FOUND && b2h_process_continue(NOBODY) == ERROR_FILE_NOT_FOUND);

    /* Ended before the wait, and any of several. */
    NEED(start("r", "1", &a) == OK && start("w", NULL, &b) == OK);
    NEED(b2h_process_wait(0, &end, SOON) == OK && end.number == a && end.result == 1);
    NEED(start("r", "2", &a) == OK);
    sleep_ms(50);
    NEED(b2h_process_wait(0, &end, SOON) == OK && end.number == a && end.result == 2);
    NEED(b2h_process_end(b) == OK && b2h_process_wait(0, &end, SOON) == OK && end.number == b);
    NEED(end.how == B2H_STOPPED && b2h_process_wait(0, &end, 0) == ERROR_NOT_FOUND);

    NEED(b2h_process_start("/tmp/none.prog", NULL, NULL, NULL, NULL, &a) == ERROR_FILE_NOT_FOUND);
    NEED(b2h_process_start(NULL, NULL, NULL, NULL, NULL, &a) == ERROR_BAD_REQUEST);
    NEED(b2h_process_wait(0, NULL, 0) == ERROR_NOT_FOUND);
    NEED(b2h_process_end(0) == ERROR_BAD_REQUEST && b2h_process_pause(-1) == ERROR_BAD_REQUEST);
    return 0;
}

/* More than the entries kept ready, started without the library too. */
static int many(void)
{
    enum { COUNT = 20 };
    int numbers[COUNT], unknown;

    for (int i = 0; i < COUNT; i++)
        NEED(start("r", "3", &numbers[i]) == OK);
    for (int i = COUNT - 1; i >= 0; i--)
        NEED(ended(numbers[i], B2H_FINISHED, 3));
    NEED(start_untold("r", "9", &unknown) == OK);
    for (int i = 0; b2h_process_wait(unknown, NULL, 0) == ERROR_NOT_FOUND; i++) {
        NEED(i < SOON / 5);
        sleep_ms(5);
    }
    NEED(b2h_process_wait(0, NULL, 0) == ERROR_NOT_FOUND);
    return 0;
}

/* Until it isn't in /proc: its end was sent before that. */
static bool is_gone(int number)
{
    Error e = OK;

    for (int i = 0; i < SOON / 5 && e == OK; i++) {
        e = b2h_process_continue(number);
        if (e == OK)
            sleep_ms(5);
    }
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE;
}

static bool any_ended(int number, B2hEndHow how, int result)
{
    B2hEnd end;

    return b2h_process_wait(0, &end, SOON) == OK && end.number == number && end.how == how && end.result == result;
}

static bool change_is(int number, B2hChangeType type)
{
    B2hChange change;

    return b2h_process_wait_change(0, &change, SOON) == OK && change.type == type && change.end.number == number;
}

/* Started without the library, which is then told. */
static int adding(void)
{
    int a, b;

    NEED(b2h_process_add_child(0) == ERROR_BAD_REQUEST && b2h_process_add_child(-1) == ERROR_BAD_REQUEST);
    NEED(start("w", NULL, &a) == OK && b2h_process_add_child(a) == ERROR_BAD_REQUEST);
    NEED(b2h_process_end(a) == OK && ended(a, B2H_STOPPED, 0));

    /* Told before its end. */
    NEED(start_untold("w", NULL, &a) == OK && b2h_process_wait(0, NULL, 0) == ERROR_NOT_FOUND);
    NEED(b2h_process_add_child(a) == OK && b2h_process_add_child(a) == ERROR_BAD_REQUEST);
    NEED(b2h_process_wait(0, NULL, 0) == ERROR_TIME_LIMIT && b2h_process_wait(a, NULL, 0) == ERROR_TIME_LIMIT);
    NEED(b2h_process_pause(a) == OK && change_is(a, B2H_CHILD_PAUSED));
    NEED(b2h_process_continue(a) == OK && change_is(a, B2H_CHILD_CONTINUED));
    NEED(b2h_process_end(a) == OK && any_ended(a, B2H_STOPPED, 0));
    NEED(start_untold("r", "8", &a) == OK && b2h_process_add_child(a) == OK && ended(a, B2H_FINISHED, 8));
    NEED(b2h_process_wait(a, NULL, 0) == ERROR_NOT_FOUND);

    /* Told after it, which keeps its place before one that ended later. */
    NEED(start_untold("r", "7", &a) == OK && is_gone(a) && b2h_process_wait(0, NULL, 0) == ERROR_NOT_FOUND);
    NEED(start("r", "6", &b) == OK && is_gone(b) && b2h_process_wait(NOBODY, NULL, 0) == ERROR_NOT_FOUND);
    NEED(b2h_process_add_child(a) == OK && b2h_process_add_child(a) == ERROR_BAD_REQUEST);
    NEED(any_ended(a, B2H_FINISHED, 7) && any_ended(b, B2H_FINISHED, 6));
    NEED(b2h_process_wait(0, NULL, 0) == ERROR_NOT_FOUND);
    return 0;
}

/* ---- What they get ---- */

static int pipes(void)
{
    Stream *to, *from, *read[2], *write[2];
    int a, b;
    char byte;

    NEED(b2h_pipe_create(&read[0], &to) == OK && b2h_pipe_create(&read[1], &write[0]) == OK);
    NEED(b2h_pipe_create(&from, &write[1]) == OK);
    NEED(start_with("c", NULL, NULL, read[0], write[0], &a) == OK);
    NEED(start_with("c", NULL, NULL, read[1], write[1], &b) == OK);
    for (int i = 0; i < 2; i++)
        NEED(res2h_stream_close(read[i]) == OK && res2h_stream_close(write[i]) == OK);
    NEED(res2h_stream_write(to, "through two", 11, NULL, SOON) == OK && reads(from, "through two"));
    NEED(res2h_stream_read(from, &byte, 1, NULL, 30) == ERROR_TIME_LIMIT); /* ours is still open */
    NEED(res2h_stream_close(to) == OK && res2h_stream_read(from, &byte, 1, NULL, SOON) == ERROR_STREAM_END);
    NEED(ended(b, B2H_FINISHED, 0) && ended(a, B2H_FINISHED, 0) && res2h_stream_close(from) == OK);
    return 0;
}

/* The program's own output, which the kernel's test reads, goes to a child that gets none. */
static int inherits(void)
{
    Stream *read, *write;
    int a;

    NEED(b2h_pipe_create(&read, &write) == OK && b2h_program_set_env("COLOR", "red") == OK);
    NEED(b2h_program_set_folder("/tmp") == OK);
    NEED(start_with("t", NULL, NULL, NULL, write, &a) == OK && reads(read, "library-child red /tmp"));
    NEED(ended(a, B2H_FINISHED, 0) && b2h_program_set_env("COLOR", NULL) == OK);
    NEED(start_with("t", NULL, NULL, NULL, write, &a) == OK && reads(read, "library-child none /tmp"));
    NEED(ended(a, B2H_FINISHED, 0) && res2h_stream_close(read) == OK && res2h_stream_close(write) == OK);
    NEED(start("t", NULL, &a) == OK && ended(a, B2H_FINISHED, 0));
    return 0;
}

/* ---- Signals ---- */

static bool next_is(B2hSignalType type, int number)
{
    B2hSignal s;

    return b2h_signal_read(&s, SOON) == OK && s.type == type && s.child.number == number && s.sender == 0;
}

static int stopping(void)
{
    Stream *read, *write;
    int a, its;

    NEED(b2h_pipe_create(&read, &write) == OK);
    for (int i = 0; i < 2; i++) { /* one that doesn't read its signals, and one that does */
        NEED(start_with(i == 0 ? "f" : "F", NULL, NULL, NULL, write, &a) == OK);
        NEED(res2h_stream_read(read, &its, sizeof its, NULL, SOON) == OK && b2h_process_stop(a) == OK);
        NEED(i == 0 ? ended(a, B2H_STOPPED, 0) : ended(a, B2H_FINISHED, 7));
        NEED(b2h_process_end(its) == OK);
    }
    NEED(start_with("i", NULL, NULL, NULL, write, &a) == OK && reads(read, "ready"));
    NEED(b2h_process_stop(a) == OK && b2h_process_wait(a, NULL, 50) == ERROR_TIME_LIMIT);
    NEED(b2h_process_end(a) == OK && ended(a, B2H_STOPPED, 0));
    NEED(res2h_stream_close(read) == OK && res2h_stream_close(write) == OK);
    return 0;
}

static int pausing(void)
{
    int a;

    NEED(start("w", NULL, &a) == OK && b2h_process_continue(a) == OK);
    NEED(b2h_process_pause(a) == OK && b2h_process_pause(a) == OK && change_is(a, B2H_CHILD_PAUSED));
    NEED(b2h_process_continue(a) == OK && change_is(a, B2H_CHILD_CONTINUED));
    NEED(b2h_process_wait_change(a, NULL, 0) == ERROR_TIME_LIMIT);
    NEED(b2h_process_pause(a) == OK && b2h_process_continue(a) == OK); /* the last counts */
    NEED(b2h_process_wait(a, NULL, 10) == ERROR_TIME_LIMIT && change_is(a, B2H_CHILD_CONTINUED));
    NEED(b2h_process_pause(a) == OK && b2h_process_end(a) == OK && ended(a, B2H_STOPPED, 0)); /* only the end */
    NEED(b2h_process_wait_change(a, NULL, 0) == ERROR_NOT_FOUND);
    return 0;
}

static int reading(void)
{
    char own[12], text[66], false_end[] = "ended 00000000000000";
    Stream *read, *write;
    Handle *signals;
    B2hSignal s;
    int a, b;

    write_number(own, process_own()->number);
    NEED(b2h_signal_read(&s, 0) == ERROR_TIME_LIMIT && b2h_signal_read(&s, 20) == ERROR_TIME_LIMIT);

    /* An end goes to both. */
    NEED(start("r", "4", &a) == OK && next_is(B2H_SIGNAL_CHILD_ENDED, a) && ended(a, B2H_FINISHED, 4));
    NEED(start("r", "4", &a) == OK && ended(a, B2H_FINISHED, 4) && next_is(B2H_SIGNAL_CHILD_ENDED, a));

    /* A program that lies about a child. */
    NEED(start("w", NULL, &a) == OK);
    strcat(write_number(false_end + 6, a), " 0");
    NEED(start_with("s", own, false_end, NULL, NULL, &b) == OK && ended(b, B2H_FINISHED, 0));
    NEED(b2h_signal_read(&s, SOON) == OK && s.type == B2H_SIGNAL_OTHER && s.sender == b && s.child.number == 0);
    NEED(strcmp(s.text, false_end) == 0 && next_is(B2H_SIGNAL_CHILD_ENDED, b));
    NEED(b2h_process_wait(a, NULL, 0) == ERROR_TIME_LIMIT);

    /* Together with another stream, and a signal that came just before. */
    NEED(b2h_signal_handle(&signals) == OK && b2h_pipe_create(&read, &write) == OK);
    Wait waits[] = { { signals, WAIT_READ, false }, { HANDLE(read), WAIT_READ, false } };
    NEED(res2h_wait(waits, 2, 20) == ERROR_TIME_LIMIT && res2h_stream_write(write, "x", 1, NULL, 0) == OK);
    NEED(res2h_wait(waits, 2, SOON) == OK && !waits[0].ready && waits[1].ready && reads(read, "x"));
    NEED(b2h_signal_send(process_own()->number, "hello") == OK);
    NEED(res2h_wait(waits, 2, SOON) == OK && waits[0].ready && b2h_signal_read(&s, 0) == OK);
    NEED(strcmp(s.text, "hello") == 0 && s.sender == process_own()->number);
    NEED(b2h_process_pause(a) == OK && res2h_wait(waits, 2, SOON) == OK && next_is(B2H_SIGNAL_CHILD_PAUSED, a));
    NEED(b2h_process_end(a) == OK && ended(a, B2H_STOPPED, 0) && next_is(B2H_SIGNAL_CHILD_ENDED, a));
    NEED(res2h_stream_close(read) == OK && res2h_stream_close(write) == OK);

    /* The sizes, and "stop", which no longer ends it. */
    memset(text, 'm', sizeof text);
    text[65] = '\0';
    NEED(b2h_signal_send(process_own()->number, text) == ERROR_BAD_REQUEST);
    NEED(b2h_signal_send(process_own()->number, "") == ERROR_BAD_REQUEST);
    text[64] = '\0';
    NEED(b2h_signal_send(process_own()->number, text) == OK && b2h_signal_read(&s, 0) == OK);
    NEED(strcmp(s.text, text) == 0 && b2h_process_stop(process_own()->number) == OK);
    NEED(next_is(B2H_SIGNAL_OTHER, 0) == false && b2h_signal_read(&s, 0) == ERROR_TIME_LIMIT);

    /* Of 70, the last 64 stay. */
    for (int i = 0; i < 70; i++)
        NEED(b2h_signal_send(process_own()->number, write_number(text, i)) == OK);
    for (int i = 6; i < 70; i++)
        NEED(b2h_signal_read(&s, 0) == OK && atoi(s.text) == i);
    NEED(b2h_signal_read(&s, 0) == ERROR_TIME_LIMIT);
    return 0;
}

/* ---- Several threads ---- */

#define THREADS 4

typedef struct {
    int number; /* the child; 0: reads a signal instead */
    uint32_t limit_ms;
    Error error;
    B2hEnd end;
} Waiting;

static int done;

static void wait_in_thread(void *data)
{
    Waiting *w = data;
    B2hSignal signal;

    if (w->number) {
        w->error = b2h_process_wait(w->number, &w->end, w->limit_ms);
    } else {
        w->error = b2h_signal_read(&signal, w->limit_ms);
        w->end = signal.child;
    }
    __atomic_add_fetch(&done, 1, __ATOMIC_SEQ_CST);
}

/* The memory of a thread that has just ended may take a moment to come back. */
static bool start_apart(void (*run)(void *), void *data)
{
    int number;

    for (int i = 0; i < 100; i++) {
        Error e = thread_start("apart", run, data, 16384, &number);

        if (e != ERROR_NO_MEMORY)
            return e == OK;
        sleep_ms(5);
    }
    return false;
}

static bool wait_apart(Waiting *w)
{
    return start_apart(wait_in_thread, w);
}

static bool all_done(int count)
{
    for (int i = 0; i < SOON && __atomic_load_n(&done, __ATOMIC_SEQ_CST) < count; i++)
        sleep_ms(1);
    return __atomic_load_n(&done, __ATOMIC_SEQ_CST) == count;
}

/* Each child ends when the pipe to it is closed: in each round in another order. */
static int each_its_own(int times)
{
    for (int round = 0; round < times; round++) {
        Waiting w[THREADS] = { 0 };
        Stream *read, *write[THREADS];
        int left = THREADS, rest = round;

        __atomic_store_n(&done, 0, __ATOMIC_SEQ_CST);
        for (int i = 0; i < THREADS; i++) {
            NEED(b2h_pipe_create(&read, &write[i]) == OK);
            NEED(start_with("c", NULL, NULL, read, NULL, &w[i].number) == OK && res2h_stream_close(read) == OK);
            w[i].limit_ms = SOON;
            NEED(wait_apart(&w[i]));
        }
        for (; left > 0; rest /= left, left--) {
            int which = rest % left;

            NEED(res2h_stream_close(write[which]) == OK);
            write[which] = write[left - 1];
        }
        NEED(all_done(THREADS));
        for (int i = 0; i < THREADS; i++)
            NEED(w[i].error == OK && w[i].end.number == w[i].number && w[i].end.how == B2H_FINISHED);
    }
    return 0;
}

static int different_waits(void)
{
    Waiting brief = { .limit_ms = 40 }, waits = { .limit_ms = SOON }, signal = { .limit_ms = SOON };

    /* The one that reads leaves, and another must take its place. */
    NEED(start("w", NULL, &brief.number) == OK && start("w", NULL, &waits.number) == OK);
    __atomic_store_n(&done, 0, __ATOMIC_SEQ_CST);
    NEED(wait_apart(&brief));
    sleep_ms(10);
    NEED(wait_apart(&waits) && all_done(1) && brief.error == ERROR_TIME_LIMIT);
    NEED(b2h_process_end(waits.number) == OK && all_done(2) && waits.error == OK);

    /* One waits for a child while another reads signals. */
    NEED(wait_apart(&signal));
    sleep_ms(10);
    NEED(b2h_process_end(brief.number) == OK && ended(brief.number, B2H_STOPPED, 0) && all_done(3));
    NEED(signal.error == OK && signal.end.number == brief.number);
    return 0;
}

#define ADDED 20

typedef struct {
    int numbers[ADDED];
    int line; /* of the first error */
} Several;

static int add_several(int *numbers)
{
    for (int i = 0; i < ADDED; i++) {
        NEED(start_untold("r", "2", &numbers[i]) == OK);
        if (i % 2) { /* the one that waits has read its end; also of the last, after which nothing else wakes it */
            NEED(is_gone(numbers[i]));
            sleep_ms(5);
        }
        NEED(b2h_process_add_child(numbers[i]) == OK);
    }
    return 0;
}

/* Without a limit: a wait that nobody wakes would find the end when its limit comes. */
static int take_several(int *numbers)
{
    for (int i = 0; i < ADDED; i++) {
        B2hEnd end;

        NEED(b2h_process_wait(0, &end, FOREVER) == OK && end.how == B2H_FINISHED && end.result == 2);
        numbers[i] = end.number;
    }
    return 0;
}

static void add_in_thread(void *data)
{
    Several *s = data;

    s->line = add_several(s->numbers);
    __atomic_add_fetch(&done, 1, __ATOMIC_SEQ_CST);
}

static void take_in_thread(void *data)
{
    Several *s = data;

    s->line = take_several(s->numbers);
    __atomic_add_fetch(&done, 1, __ATOMIC_SEQ_CST);
}

/* One thread waits for any child while another starts and adds them: each end comes once. */
static int adding_apart(void)
{
    int sleeper; /* so that there is always a child */

    NEED(start("w", NULL, &sleeper) == OK);
    for (int main_adds = 0; main_adds < 2; main_adds++) {
        Several here = { 0 }, apart = { 0 };

        __atomic_store_n(&done, 0, __ATOMIC_SEQ_CST);
        NEED(start_apart(main_adds ? take_in_thread : add_in_thread, &apart));
        here.line = main_adds ? add_several(here.numbers) : take_several(here.numbers);
        NEED(all_done(1) && here.line == 0 && apart.line == 0);
        for (int i = 0; i < ADDED; i++) {
            int times = 0;

            for (int j = 0; j < ADDED; j++)
                times += here.numbers[i] == apart.numbers[j];
            NEED(times == 1);
        }
        NEED(b2h_process_wait(0, NULL, 0) == ERROR_TIME_LIMIT);
    }
    NEED(b2h_process_end(sleeper) == OK && ended(sleeper, B2H_STOPPED, 0));
    return 0;
}

/* ---- */

/* This program's own `shared`: the library leaves no names there. */
static bool nothing_left(void)
{
    char path[40] = "/proc/";
    B2hFileInfo item;
    B2hFolder *folder;

    strcat(write_number(path + 6, process_own()->number), "/shared");
    if (b2h_folder_open(path, &folder) != OK)
        return false;

    Error e = b2h_folder_next(folder, &item);

    b2h_folder_close(folder);
    return e == ERROR_KEYS_END;
}

static int run(char letter, int times)
{
    switch (letter) {
    case 'e': return ends();
    case 'm': return many();
    case 'a': return adding();
    case 'A': return adding_apart();
    case 'p': return pipes();
    case 'i': return inherits();
    case 's': return stopping();
    case 'u': return pausing();
    case 'r': return reading();
    case 't': return each_its_own(times);
    case 'd': return different_waits();
    }
    return -1;
}

int main(int count, char **args)
{
    if (count < 3)
        return -1;
    LOG(""); /* before there are other threads */

    int result = run(args[1][0], atoi(args[2]));

    if (result == 0)
        NEED(nothing_left());
    return result;
}
