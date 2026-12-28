#include "log.h"

#include <assert.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "kernel.h"
#include "part.h"
#include "platform.h"
#include "platform_limits.h"

/* Or finding a byte would be a slow division, of 64 bits. */
static_assert(LOG_SIZE > 0 && (LOG_SIZE & (LOG_SIZE - 1)) == 0, "LOG_SIZE must be a power of two");

/* A line, its newline and the zero that snprintf adds. */
typedef char Line[LOG_LINE_MAX + 2];

/* Who needs both takes cable_lock first. Nothing is written on the console with log_lock, since it
 * takes long and whoever logs would wait. */
static Lock log_lock;   /* covers the memory: from here to idle */
static Lock cable_lock; /* covers the console and what follows idle */

static char ring[LOG_SIZE];
static uint64_t written; /* since the start; byte n is in ring[n % LOG_SIZE] */
static unsigned dropped; /* the lines whose end is no longer in memory */
static Thread *log_thread; /* NULL: whoever logs also sends */
static bool idle;          /* the console has all: the next line wakes the thread */

static bool console_off;
static uint64_t sent;       /* the console has all up to this byte, where a line begins */
static unsigned lines_sent; /* with those that were lost */
static bool leaving;        /* the console may have only a part of a line or packet */

void log_init(void)
{
    lock_init(&log_lock);
    lock_init(&cable_lock);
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

/* With log_lock. */
static void keep(const char *line, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        char *place = &ring[(written + i) % LOG_SIZE];

        dropped += written + i >= LOG_SIZE && *place == '\n';
        *place = line[i];
    }
    /* A crash may stop this thread anywhere, and then reads only whole lines. */
    atomic_signal_fence(memory_order_release);
    written += size;
}

/* With log_lock: where the first whole line begins, from this byte on. */
static uint64_t whole_line(uint64_t from)
{
    uint64_t oldest = written > LOG_SIZE ? written - LOG_SIZE : 0;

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

/* ---- Sending ---- */

/* With both locks. If the memory no longer has the next line to send, goes to the oldest whole one
 * and returns how many were lost. */
static unsigned skip_lost(void)
{
    if (written - sent <= LOG_SIZE)
        return 0;
    sent = whole_line(sent);
    unsigned lost = dropped + 1 - lines_sent; /* one more, which whole_line has skipped */
    lines_sent += lost;
    return lost;
}

/* Fills text, and returns its size. */
static size_t format_lost(char *text, size_t size, unsigned lost)
{
    return (size_t)snprintf(text, size, "(%u older lines were lost)\n", lost);
}

/* With cable_lock. False if the console already has all. */
static bool send_line(void)
{
    static Line line; /* under the lock, to spare the threads' stacks */
    size_t size = 0;

    lock(&log_lock);
    unsigned lost = skip_lost();
    while (sent + size < written && (size == 0 || line[size - 1] != '\n')) {
        line[size] = ring[(sent + size) % LOG_SIZE];
        size++;
    }
    idle = size == 0;
    unlock(&log_lock);
    if (size == 0)
        return false;

    leaving = true;
    if (lost > 0) {
        char text[64];

        console_send(text, format_lost(text, sizeof text, lost));
    }
    console_send(line, size);
    sent += size;
    lines_sent++;
    leaving = false;
    return true;
}

/* A line at a time, so that a packet of the PC link waits for one at most. */
static void run_log(void *arg)
{
    (void)arg;
    for (;;) {
        lock(&cable_lock);
        bool any = !console_off && send_line();
        unlock(&cable_lock);
        if (!any)
            thread_sleep(FOREVER);
    }
}

void log_start(void)
{
    Thread *t = thread_create("log", run_log, NULL, LOG_STACK_SIZE, PRIORITY_LOW);

    if (!t)
        kernel_crash("cannot create the thread of the log");
    lock(&log_lock);
    log_thread = t;
    unlock(&log_lock);
}

void log_drain(void)
{
    lock(&log_lock);
    uint64_t end = written; /* others may go on logging */
    unlock(&log_lock);

    for (bool more = true; more;) {
        lock(&cable_lock);
        more = !console_off && sent < end && send_line();
        unlock(&cable_lock);
    }
}

/* ---- Logging ---- */

static void log_line(const char *part, const char *level, const char *format, va_list args)
{
    static Line line; /* under the lock, to spare the threads' stacks */

    lock(&log_lock);
    keep(line, format_line(line, part, level, format, args));
    Thread *sender = log_thread;
    bool wake = idle;
    idle = false;
    unlock(&log_lock);

    if (!sender)
        log_drain();
    else if (wake)
        thread_wake(sender);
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
    lock(&cable_lock);
    leaving = true;
    link_write(bytes, size);
    leaving = false;
    unlock(&cable_lock);
}

void log_write_text(const char *text, size_t size)
{
    bool locked = !part_after_crash(); /* then whoever holds it may never run again */

    if (locked) {
        log_drain(); /* the lines that came before it */
        lock(&cable_lock);
    }
    console_write(text, size);
    if (locked)
        unlock(&cable_lock);
}

/* What the console doesn't have yet. The other threads stopped anywhere, maybe with the locks, so
 * the numbers may not fit together: whatever they are, it ends. */
static void send_rest_crashed(void)
{
    if (leaving || console_off) /* the cursor may be anywhere in a line */
        console_write("\n", 1);
    if (sent > written)
        sent = whole_line(0);
    unsigned lost = skip_lost();
    if (lost > 0) {
        char text[64];

        console_write(text, format_lost(text, sizeof text, lost));
    }
    while (sent < written) {
        size_t start = sent % LOG_SIZE;
        size_t size = written - sent < LOG_SIZE - start ? written - sent : LOG_SIZE - start;

        console_write(ring + start, size);
        sent += size;
    }
}

void log_crash(const char *format, va_list args)
{
    static Line line; /* its own: the crash may have come while log_line used the other */
    size_t size = format_line(line, "kernel", "CRASH: ", format, args);

    send_rest_crashed();
    /* The console first: it matters more, and keep could find the ring half changed. */
    console_write(line, size);
    keep(line, size);
    sent = written;
}

void log_set_console(bool on)
{
    lock(&cable_lock);
    bool again = on && console_off;
    console_off = !on;
    if (again)
        console_send("\n", 1); /* the cursor may be anywhere in a line */
    unlock(&cable_lock);
    if (!again)
        return;

    lock(&log_lock);
    Thread *sender = log_thread;
    unlock(&log_lock);
    if (sender)
        thread_wake(sender);
    else
        log_drain();
}

size_t log_read(char *buf, size_t size)
{
    bool locked = !part_after_crash(); /* then whoever holds it may never run again */
    if (locked)
        lock(&log_lock);

    uint64_t from = whole_line(written > size ? written - size : 0);
    size_t copied = 0;
    while (from < written)
        buf[copied++] = ring[from++ % LOG_SIZE];

    if (locked)
        unlock(&log_lock);
    return copied;
}
