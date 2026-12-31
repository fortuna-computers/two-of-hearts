/* Writes to its `output` what comes in the stream of its first argument, each message as a line, after the line
 * "ready". Until "stop", with 0. After an error, its number. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define LONGEST 64

static Error open_signals(Stream **signals)
{
    char path[32] = "/proc/", digits[12];
    size_t count = 0, size = 6;

    for (int number = process_own()->number; number; number /= 10)
        digits[count++] = (char)('0' + number % 10);
    while (count)
        path[size++] = digits[--count];
    memcpy(path + size, "/signals", sizeof "/signals");
    return stream_open(path, OPEN_READ, signals, 0);
}

/* Writes one message, if there is one. */
static Error copy_event(Stream *events, Stream *output)
{
    char line[LONGEST + 1];
    size_t size;
    Error e = stream_read(events, line, LONGEST, &size, 0);

    if (e != OK)
        return e;
    line[size++] = '\n';
    return stream_write(output, line, size, NULL, FOREVER);
}

static Error read_until_stop(Stream *events, Stream *signals, Stream *output)
{
    Wait waits[] = { { HANDLE(events), WAIT_READ, false }, { HANDLE(signals), WAIT_READ, false } };
    char text[LONGEST];
    size_t size;
    Error e;

    while ((e = res_wait(waits, 2, FOREVER)) == OK) {
        /* The events first, so that those from before the "stop" are written. */
        if (waits[0].ready)
            e = copy_event(events, output);
        else if ((e = stream_read(signals, text, sizeof text, &size, 0)) == OK && size == 4 &&
                 memcmp(text, "stop", 4) == 0)
            return OK;
        if (e != OK)
            return e;
    }
    return e;
}

int main(int argc, char **argv)
{
    Stream *events, *signals, *output;

    if (argc != 2)
        return ERROR_BAD_REQUEST;
    Error e = get_inherited_stream("output", &output);
    if (e == OK)
        e = open_signals(&signals);
    if (e == OK)
        e = stream_open(argv[1], OPEN_READ, &events, 0);
    if (e == OK)
        e = stream_write(output, "ready\n", 6, NULL, FOREVER);
    if (e == OK)
        e = read_until_stop(events, signals, output);
    return (int)e;
}
