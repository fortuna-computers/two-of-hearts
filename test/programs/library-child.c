/* The children that library-process.c and library-on-signal.c start. The first argument is a letter that says what it does. */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

/* Until the input ends. */
static int copy(void)
{
    char part[256];
    size_t got;

    while (res2h_stream_read(b2h_program_input(), part, sizeof part, &got, FOREVER) == OK)
        if (res2h_stream_write(b2h_program_output(), part, got, NULL, FOREVER) != OK)
            return 1;
    return 0;
}

static void write_text(const char *text)
{
    res2h_stream_write(b2h_program_output(), text, strlen(text), NULL, FOREVER);
}

static int tell_start(char **args)
{
    const char *value = b2h_program_env("COLOR");

    write_text(args[0]);
    write_text(" ");
    write_text(value ? value : "none");
    write_text(" ");
    write_text(b2h_program_folder());
    return 0;
}

/* Waits for a child of its own, which never ends. Whoever reads the output knows when. reads: it reads its signals. */
static int wait_for_child(bool reads)
{
    const char *args[] = { "library-child", "w", NULL };
    B2hSignal signal;
    int number;

    if (reads && b2h_signal_read(&signal, 0) != ERROR_TIME_LIMIT)
        return 1;
    if (b2h_process_start("/tmp/library-child.prog", args, NULL, NULL, NULL, &number) != OK ||
        b2h_process_wait(number, NULL, 0) != ERROR_TIME_LIMIT)
        return 2;
    res2h_stream_write(b2h_program_output(), &number, sizeof number, NULL, FOREVER);
    if (!reads)
        return b2h_process_wait(number, NULL, FOREVER) == OK ? 3 : 4;

    /* The wait puts the "stop" in the queue, and goes on. */
    if (b2h_process_wait(number, NULL, 300) != ERROR_TIME_LIMIT)
        return 5;
    return b2h_signal_read(&signal, 5000) == OK && signal.type == B2H_SIGNAL_STOP ? 7 : 6;
}

static int ignore_stop(void)
{
    B2hSignal signal;

    if (b2h_signal_read(&signal, 0) != ERROR_TIME_LIMIT)
        return 1;
    write_text("ready");
    for (;;)
        b2h_signal_read(&signal, FOREVER);
}

/* After a moment, so that whoever started it is already doing something else. */
static int send_late(int to, const char *text)
{
    sleep_ms(30);
    return b2h_signal_send(to, text) == OK ? 0 : 1;
}

int main(int count, char **args)
{
    if (count < 2)
        return 42; /* only its name */
    switch (args[1][0]) {
    case 'r': return atoi(args[2]);
    case 'x': *(volatile int *)8 = 1; return 0;
    case 'w': sleep_ms(FOREVER); return 0;
    case 'c': return copy();
    case 't': return tell_start(args);
    case 'i': return ignore_stop();
    case 's': return b2h_signal_send(atoi(args[2]), args[3]) == OK ? 0 : 1;
    case 'l': return send_late(atoi(args[2]), args[3]);
    case 'f': return wait_for_child(false);
    case 'F': return wait_for_child(true);
    }
    return -1;
}
