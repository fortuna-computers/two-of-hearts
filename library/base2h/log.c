/* base2h: the log. */
#include "log.h"

#define _DEFAULT_SOURCE /* strnlen isn't in standard C */

#include <stdarg.h>
#include <string.h>

#include "../res2h/res2h.h"

#define LINE_SIZE 256

static Stream *log_stream(void)
{
    static Stream *kept;
    Stream *stream = __atomic_load_n(&kept, __ATOMIC_ACQUIRE);

    if (stream || res2h_stream_open("/dev/log", OPEN_WRITE, &stream, 0) != OK)
        return stream;

    Stream *first = NULL;

    if (__atomic_compare_exchange_n(&kept, &first, stream, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return stream;
    res2h_stream_close(stream); /* another thread was first */
    return first;
}

void log_line(const char *first, ...)
{
    Stream *stream = log_stream();
    char line[LINE_SIZE];
    size_t size = 0;
    va_list texts;

    if (!stream)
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
