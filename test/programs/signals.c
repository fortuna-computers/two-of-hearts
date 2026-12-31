/* Uses signals in the way that the letter of the second argument says; the third is a number: of a program, or
 * of milliseconds. Returns 0, or the line of the first thing that wasn't as it should, which it also logs. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

#define SELF "/tmp/signals.prog"
#define SAVED "/tmp/saved"

static size_t write_number(char *to, int number)
{
    size_t size = 0, digits = 1;

    for (int rest = number / 10; rest; rest /= 10)
        digits++;
    for (size_t i = digits; i-- > 0; number /= 10, size++)
        to[i] = (char)('0' + number % 10);
    return size;
}

static int fail(int line)
{
    char text[] = "failed in line 0000";

    write_number(text + sizeof text - 5, 1000 + line);
    LOG(text);
    return line;
}

/* With its number, so that the test finds this line and not another program's. */
static void log_ready(void)
{
    char text[20] = "ready ";

    log_text(text, 6 + write_number(text + 6, process_own()->number));
}

static int read_number(const char *text)
{
    int number = 0;

    while (*text >= '0' && *text <= '9')
        number = number * 10 + *text++ - '0';
    return number;
}

static Error open_signals(int number, unsigned how, Stream **stream)
{
    char path[40] = "/proc/";
    size_t size = 6 + write_number(path + 6, number);

    memcpy(path + size, "/signals", sizeof "/signals");
    return stream_open(path, how, stream, 0);
}

static bool is_stop(const char *text, size_t size)
{
    return size == 4 && memcmp(text, "stop", 4) == 0;
}

/* Returns when "stop" comes. */
static Error wait_stop(Stream *own)
{
    char text[64];
    size_t got;
    Error e;

    do
        e = stream_read(own, text, sizeof text, &got, FOREVER);
    while (e == OK && !is_stop(text, got));
    return e;
}

static int answer(void)
{
    Stream *own;

    NEED(open_signals(process_own()->number, OPEN_READ, &own) == OK);
    log_ready();
    NEED(wait_stop(own) == OK);
    return 0;
}

/* Opens it, closes it at once, and never looks at it again. */
static int ignore(void)
{
    Stream *own;

    NEED(open_signals(process_own()->number, OPEN_READ, &own) == OK && stream_close(own) == OK);
    log_ready();
    sleep_ms(FOREVER);
    return fail(__LINE__);
}

/* Only writes to its own, which doesn't count as opening it. */
static int write_own(void)
{
    Stream *own;

    NEED(open_signals(process_own()->number, OPEN_WRITE, &own) == OK);
    NEED(stream_write(own, "hello", 5, NULL, 0) == OK);
    log_ready();
    sleep_ms(FOREVER);
    return fail(__LINE__);
}

static int stop_itself(void)
{
    Stream *own;

    NEED(open_signals(process_own()->number, OPEN_WRITE, &own) == OK);
    stream_write(own, "stop", 4, NULL, 0);
    return fail(__LINE__); /* it ended when the call did */
}

/* Takes 100 ms to save. */
static int save(void)
{
    Stream *own, *file;

    NEED(open_signals(process_own()->number, OPEN_READ, &own) == OK);
    log_ready();
    NEED(wait_stop(own) == OK);
    sleep_ms(100);
    NEED(stream_open(SAVED, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file, 0) == OK);
    NEED(stream_write(file, "saved", 5, NULL, FOREVER) == OK && stream_close(file) == OK);
    return 0;
}

static int send(int to, const char *text, size_t size)
{
    Stream *stream;

    NEED(open_signals(to, OPEN_WRITE, &stream) == OK);
    NEED(stream_write(stream, text, size, NULL, FOREVER) == OK && stream_close(stream) == OK);
    return 0;
}

/* Reads what came in the first ms milliseconds, and logs each message with its sender. */
static int log_late(int ms)
{
    char text[64 + 1 + 64], sender[64];
    size_t got;
    Stream *own;

    sleep_ms((uint32_t)ms);
    NEED(open_signals(process_own()->number, OPEN_READ, &own) == OK);
    while (stream_read_from(own, text, 64, &got, sender, sizeof sender, 0) == OK) {
        text[got++] = '|';
        for (const char *s = sender; *s; s++)
            text[got++] = *s;
        log_text(text, got);
    }
    LOG("read all");
    return 0;
}

/* Has a child that answers "stop" or one that doesn't open its signals, stops it, hears of it, and does it
 * again; now and then it also stops a neighbor. Until it is stopped itself. */
static int live(void)
{
    const char *args[] = { "signals", "a", "0", NULL };
    char text[64];
    size_t got;
    int number, own_number = process_own()->number;
    Stream *own, *other;

    NEED(open_signals(own_number, OPEN_READ, &own) == OK);
    for (unsigned round = (unsigned)own_number;; round++) {
        const ProcessDescription child = { .path = SELF, .args = args,
                                           .ends_with_parent = round % 2 };

        args[1] = round % 3 ? "a" : "z";
        Error e = process_start(&child, &number);
        NEED(e == OK || e == ERROR_NO_MEMORY);
        sleep_ms(round % 5);
        if (e == OK && open_signals(number, OPEN_WRITE, &other) == OK) {
            stream_write(other, "stop", 4, NULL, 1000);
            stream_close(other);
        }
        if (round % 7 == 0 && open_signals(own_number - (int)(round % 30) - 1, OPEN_WRITE, &other) == OK) {
            stream_write(other, "stop", 4, NULL, 100);
            stream_close(other);
        }
        while (e == OK) { /* until the child has ended */
            NEED(stream_read(own, text, sizeof text, &got, FOREVER) == OK);
            if (is_stop(text, got))
                return 0;
            text[got < sizeof text ? got : sizeof text - 1] = '\0';
            if (got > 6 && memcmp(text, "ended ", 6) == 0 && read_number(text + 6) == number)
                break;
        }
    }
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return fail(__LINE__);
    int number = read_number(argv[2]);

    switch (argv[1][0]) {
    case 'a': return answer();
    case 'i': return ignore();
    case 'o': return write_own();
    case 'k': return stop_itself();
    case 's': return save();
    case 'S': return send(number, "stop", 4);
    case 'E': return send(number, "ended 14 0", 10);
    case 'l': return log_late(number);
    case 'm': return live();
    case 'r': return number;
    case 'c': sleep_ms((uint32_t)number); *(volatile int *)8 = 1; break;
    case 'z': sleep_ms(FOREVER);
    }
    return fail(__LINE__);
}
