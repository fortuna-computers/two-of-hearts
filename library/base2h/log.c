/* base2h: the log. */
#include "log.h"

#define _DEFAULT_SOURCE /* strnlen isn't in standard C */

#include <stdarg.h>
#include <string.h>

#include "../res2h/res2h.h"

#define LINE_SIZE 256
#define LIMIT_MS  1000

/* Opened at the first use and kept. */
static Error log_stream(Stream **log)
{
    static Stream *kept;
    Stream *stream = __atomic_load_n(&kept, __ATOMIC_ACQUIRE);

    if (!stream) {
        Error e = res2h_stream_open("/dev/log", OPEN_WRITE, &stream, 0);

        if (e != OK)
            return e;

        Stream *first = NULL;

        if (!__atomic_compare_exchange_n(&kept, &first, stream, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            res2h_stream_close(stream); /* another thread was first */
            stream = first;
        }
    }
    *log = stream;
    return OK;
}

Error b2h_log(const char *text)
{
    size_t size = strlen(text);
    Stream *log;

    if (size == 0)
        return OK;

    Error e = log_stream(&log);

    return e != OK ? e : res2h_stream_write(log, text, size, NULL, LIMIT_MS);
}

void log_line(const char *first, ...)
{
    Stream *stream;
    char line[LINE_SIZE];
    size_t size = 0;
    va_list texts;

    if (log_stream(&stream) != OK)
        return;
    va_start(texts, first);
    for (const char *text = first; text; text = va_arg(texts, const char *)) {
        size_t length = strnlen(text, sizeof line - size);

        memcpy(line + size, text, length);
        size += length;
    }
    va_end(texts);
    res2h_stream_write(stream, line, size, NULL, FOREVER);
}
