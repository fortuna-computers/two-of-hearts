#include "log.h"

#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "part.h"
#include "platform.h"
#include "platform_limits.h"

/* written wraps around. */
static_assert(LOG_SIZE > 0 && (LOG_SIZE & (LOG_SIZE - 1)) == 0, "LOG_SIZE must be a power of two");

/* A line, its newline and the zero that snprintf adds. */
typedef char Line[LOG_LINE_MAX + 2];

static Lock log_lock; /* covers all below and the console, so that lines never mix */
static char ring[LOG_SIZE];
static size_t written; /* since the start; byte n is in ring[n % LOG_SIZE] */
static bool console_off;
static size_t missed_from; /* the value of written when the console was turned off */
static unsigned missed;    /* the lines since then */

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
        ring[written++ % LOG_SIZE] = line[i];
}

static void log_line(const char *part, const char *level, const char *format, va_list args)
{
    static Line line; /* under the lock, to spare the threads' stacks */

    lock(&log_lock);
    size_t size = format_line(line, part, level, format, args);
    keep(line, size);
    if (console_off)
        missed++;
    else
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

void log_write_packet(const void *bytes, size_t size)
{
    lock(&log_lock);
    link_write(bytes, size);
    unlock(&log_lock);
}

void log_write_text(const char *text, size_t size)
{
    bool locked = !part_after_crash(); /* then whoever holds it may never run again */

    if (locked)
        lock(&log_lock);
    console_write(text, size);
    if (locked)
        unlock(&log_lock);
}

void log_crash(const char *format, va_list args)
{
    static Line line; /* its own: the crash may have come while log_line used the other */
    size_t size = format_line(line, "kernel", "CRASH: ", format, args);

    /* The console first: it matters more, and keep could find the ring half changed. */
    console_write(line, size);
    keep(line, size);
}

/* With the lock: where the first whole line begins, from this byte on. */
static size_t whole_line(size_t from)
{
    size_t oldest = written > LOG_SIZE ? written - LOG_SIZE : 0;

    if (from < oldest)
        from = oldest;
    /* Unless a line starts exactly here, skip to the next one. */
    if (from > 0 && (from == oldest || ring[(from - 1) % LOG_SIZE] != '\n')) {
        while (from < written && ring[from % LOG_SIZE] != '\n')
            from++;
        if (from < written)
            from++;
    }
    return from;
}

/* With the lock. */
static void write_missed(void)
{
    size_t from = whole_line(missed_from);
    unsigned kept = 0;

    for (size_t i = from; i < written; i++)
        kept += ring[i % LOG_SIZE] == '\n';
    console_write("\n", 1); /* the cursor may be anywhere in a line */
    if (kept < missed) {
        char text[64];
        int size = snprintf(text, sizeof text, "(%u older lines were lost)\n", missed - kept);
        console_write(text, (size_t)size);
    }
    while (from < written) {
        size_t start = from % LOG_SIZE;
        size_t size = written - from < LOG_SIZE - start ? written - from : LOG_SIZE - start;

        console_write(ring + start, size);
        from += size;
    }
}

void log_set_console(bool on)
{
    lock(&log_lock);
    if (!on && !console_off) {
        console_off = true;
        missed_from = written;
        missed = 0;
    } else if (on && console_off) {
        console_off = false;
        write_missed();
    }
    unlock(&log_lock);
}

size_t log_read(char *buf, size_t size)
{
    bool locked = !part_after_crash(); /* then whoever holds it may never run again */
    if (locked)
        lock(&log_lock);

    size_t from = whole_line(written > size ? written - size : 0);
    size_t copied = 0;
    while (from < written)
        buf[copied++] = ring[from++ % LOG_SIZE];

    if (locked)
        unlock(&log_lock);
    return copied;
}
