/* base2h: the streams of the keyboard and of the mouse. */
#include "events.h"

/* The kernel's messages have at most 16 bytes; a newer one may have longer ones, which are left out too. */
#define LONGEST 64

Error events_open(const char *path, Events *events)
{
    Error e = res2h_db_open("/dev/clock", OPEN_READ, &events->clock, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_stream_open(path, OPEN_READ, &events->stream, 0);
    if (e != OK)
        res2h_db_close(events->clock);
    return e;
}

static Error uptime(Events *events, int64_t *us)
{
    return res2h_db_get_int(events->clock, "uptime", us);
}

Error events_read(Events *events, EventReader *understand, void *event, uint32_t limit_ms)
{
    bool timed = limit_ms != 0 && limit_ms != FOREVER;
    uint32_t left = limit_ms;
    int64_t start = 0;
    Error e = timed ? uptime(events, &start) : OK;

    while (e == OK) {
        char text[LONGEST];
        size_t size;

        e = res2h_stream_read(events->stream, text, sizeof text, &size, left);
        if (e != OK || understand(text, size, event))
            break;
        if (timed) {
            int64_t now;

            e = uptime(events, &now);
            if (e == OK) {
                int64_t passed_ms = (now - start) / 1000;

                left = passed_ms < limit_ms ? limit_ms - (uint32_t)passed_ms : 0;
            }
        }
    }
    return e;
}

void events_close(Events *events)
{
    res2h_stream_close(events->stream);
    res2h_db_close(events->clock);
}
