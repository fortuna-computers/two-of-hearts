#include "log.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "platform.h"

#define RING_SIZE (64 * 1024)

/* A line, its newline and the zero that snprintf adds. */
typedef char Line[LOG_LINE_MAX + 2];

static Lock log_lock; /* covers all below and the console, so that lines never mix */
static char ring[RING_SIZE];
static size_t written; /* since the start; byte n is in ring[n % RING_SIZE] */

void log_init(void)
{
    lock_init(&log_lock);
}

/* Fills line, newline included, and returns its size. */
static size_t format_line(Line line, const char *part, const char *level,
                          const char *format, va_list args)
{
    uint64_t ms = time_now_us() / 1000;
    int length = snprintf(line, sizeof(Line), "%" PRIu64 ".%03u %s: %s",
                          ms / 1000, (unsigned)(ms % 1000), part, level);

    if (length <= LOG_LINE_MAX) {
        int more = vsnprintf(line + length, sizeof(Line) - (size_t)length, format, args);
        if (more > 0)
            length += more;
    }
    if (length > LOG_LINE_MAX) {
        length = LOG_LINE_MAX;
        memcpy(line + length - 3, "...", 3);
    }
    /* One call is always one line, whatever the text has. */
    for (int i = 0; i < length; i++)
        if ((unsigned char)line[i] < ' ' || line[i] == 0x7f)
            line[i] = '?';
    line[length] = '\n';
    return (size_t)length + 1;
}

static void keep(const char *line, size_t size)
{
    for (size_t i = 0; i < size; i++)
        ring[written++ % RING_SIZE] = line[i];
}

static void log_line(const char *part, const char *level, const char *format, va_list args)
{
    static Line line; /* under the lock, to spare the threads' stacks */

    lock(&log_lock);
    size_t size = format_line(line, part, level, format, args);
    keep(line, size);
    console_write(line, size);
    unlock(&log_lock);
}

void log_info(const char *part, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    log_line(part, "", format, args);
    va_end(args);
}

void log_error(const char *part, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    log_line(part, "ERROR: ", format, args);
    va_end(args);
}

void log_crash(const char *format, va_list args)
{
    static Line line; /* its own: the crash may have come while log_line used the other */
    size_t size = format_line(line, "kernel", "CRASH: ", format, args);

    /* The console first: it matters more, and keep could find the ring half changed. */
    console_write(line, size);
    keep(line, size);
}

size_t log_read(char *buf, size_t size)
{
    lock(&log_lock);

    size_t oldest = written > RING_SIZE ? written - RING_SIZE : 0;
    size_t from = written - oldest > size ? written - size : oldest;

    /* Unless a line starts exactly here, skip to the next one. */
    if (from > 0 && (from == oldest || ring[(from - 1) % RING_SIZE] != '\n')) {
        while (from < written && ring[from % RING_SIZE] != '\n')
            from++;
        if (from < written)
            from++;
    }
    size_t copied = 0;
    while (from < written)
        buf[copied++] = ring[from++ % RING_SIZE];

    unlock(&log_lock);
    return copied;
}
