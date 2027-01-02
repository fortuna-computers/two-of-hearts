/* The clocks of time.h, from base2h's, which are /dev/clock; and sleeping. */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>

#include "../base2h/clock.h"
#include "../res2h/res2h.h"
#include "calls.h"
#include "errors.h"
#include "gate.h"
#include "thread-record.h"
#include "waits.h"

#define SECOND_US INT64_C(1000000)
#define LONGEST_US (INT64_MAX / 2) /* so that adding the time now doesn't overflow */

/* The longest sleep at once: when the date is set, who waits for a date sees it within a second. */
#define PIECE_MS 1000

static int result(Error e)
{
    if (e == OK)
        return 0;
    errno = error_to_errno(e);
    return -1;
}

static struct timespec from_us(int64_t us)
{
    return (struct timespec){ .tv_sec = us / SECOND_US, .tv_nsec = (long)(us % SECOND_US) * 1000 };
}

/* Rounded up. */
static int64_t to_us(const struct timespec *time)
{
    if (time->tv_sec >= LONGEST_US / SECOND_US)
        return LONGEST_US;
    return time->tv_sec * SECOND_US + (time->tv_nsec + 999) / 1000;
}

static bool is_right(const struct timespec *time)
{
    return time->tv_nsec >= 0 && time->tv_nsec < 1000000000;
}

/* What the kernel says in the info of this program, or of one of its threads: `inside` is where. */
static Error read_processor_time(const char *inside, int64_t *us)
{
    char path[60];
    int64_t ms;
    Database *info;

    snprintf(path, sizeof path, "/proc/%d%s/info", process_own()->number, inside);

    Error e = res2h_db_open(path, OPEN_READ, &info, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_get_int(info, "cpu", &ms);
    res2h_db_close(info);
    if (e == OK && ms < 0)
        e = ERROR_NOT_SUPPORTED; /* unknown */
    if (e == OK)
        *us = ms * 1000;
    return e;
}

static Error processor_time(int64_t *us)
{
    return read_processor_time("", us);
}

static Error thread_time(int number, int64_t *us)
{
    char inside[30];

    snprintf(inside, sizeof inside, "/threads/%d", number);

    const Error e = read_processor_time(inside, us);

    return e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE ? ERROR_BAD_REQUEST : e; /* it has ended */
}

static bool is_processor_clock(clockid_t clock)
{
    return clock == CLOCK_PROCESS_CPUTIME_ID || clock == CLOCK_THREAD_CPUTIME_ID || IS_THREAD_CLOCK(clock);
}

static Error read_clock(clockid_t clock, int64_t *us)
{
    if (IS_THREAD_CLOCK(clock))
        return thread_time(THREAD_OF_CLOCK(clock), us);
    switch (clock) {
    case CLOCK_REALTIME: return b2h_clock_get(us);
    case CLOCK_MONOTONIC: return b2h_clock_uptime(us);
    case CLOCK_PROCESS_CPUTIME_ID: return processor_time(us);
    case CLOCK_THREAD_CPUTIME_ID: return thread_time(thread_number(), us);
    default: return ERROR_BAD_REQUEST;
    }
}

int clock_gettime(clockid_t clock, struct timespec *time)
{
    int64_t us;
    Error e = read_clock(clock, &us);

    if (e == OK)
        *time = from_us(us);
    return result(e);
}

int clock_getres(clockid_t clock, struct timespec *step)
{
    if (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC && !is_processor_clock(clock))
        return result(ERROR_BAD_REQUEST);
    if (step)
        *step = from_us(is_processor_clock(clock) ? 1000 : 1);
    return 0;
}

int clock_settime(clockid_t clock, const struct timespec *time)
{
    if (clock != CLOCK_REALTIME || !is_right(time))
        return result(ERROR_BAD_REQUEST);
    return result(b2h_clock_set(time->tv_sec < 0 ? -1 : to_us(time))); /* it refuses what is out of its years */
}

int gettimeofday(struct timeval *restrict time, void *restrict zone)
{
    int64_t us;

    (void)zone;
    if (!time)
        return 0;

    Error e = b2h_clock_get(&us);

    if (e == OK)
        *time = (struct timeval){ .tv_sec = us / SECOND_US, .tv_usec = us % SECOND_US };
    return result(e);
}

time_t time(time_t *to)
{
    struct timespec now;
    time_t seconds = clock_gettime(CLOCK_REALTIME, &now) == 0 ? now.tv_sec : -1;

    if (to)
        *to = seconds;
    return seconds;
}

int timespec_get(struct timespec *time, int base)
{
    return base == TIME_UTC && clock_gettime(CLOCK_REALTIME, time) == 0 ? base : 0;
}

clock_t clock(void)
{
    int64_t us;

    return processor_time(&us) == OK && us <= LONG_MAX ? (clock_t)us : -1;
}

/* ---- Sleeping ---- */

/* Until this clock says so. left: how much was missing when a signal came. */
static Error sleep_until(clockid_t clock, int64_t end_us, int64_t *left_us)
{
    wait_begins();
    for (;;) {
        int64_t now;
        Error e = read_clock(clock, &now);

        *left_us = end_us - now;
        if (e != OK || *left_us <= 0)
            return e;

        int64_t ms = (*left_us + 999) / 1000;

        e = sleep_piece(ms < PIECE_MS ? (uint32_t)ms : PIECE_MS);
        if (sleep_was_interrupted(e)) {
            if (read_clock(clock, &now) == OK)
                *left_us = end_us > now ? end_us - now : 0;
            return ERROR_INTERRUPTED;
        }
        if (e != OK && e != ERROR_TIME_LIMIT && e != ERROR_INTERRUPTED)
            return e;
    }
}

/* Gives the error, and leaves errno alone. */
int clock_nanosleep(clockid_t clock, int flags, const struct timespec *time, struct timespec *left)
{
    bool is_date = flags & TIMER_ABSTIME;
    int64_t left_us, now = 0;

    if (clock == CLOCK_PROCESS_CPUTIME_ID || IS_THREAD_CLOCK(clock))
        return ENOTSUP;
    if ((clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC) || !is_right(time))
        return EINVAL;
    if (time->tv_sec < 0)
        return is_date ? 0 : EINVAL;
    if (!is_date) {
        clock = CLOCK_MONOTONIC; /* setting the date doesn't change how long it is */

        Error e = read_clock(clock, &now);

        if (e != OK)
            return error_to_errno(e);
    }

    Error e = sleep_until(clock, now + to_us(time), &left_us);

    if (e == ERROR_INTERRUPTED && left && !is_date)
        *left = from_us(left_us);
    return error_to_errno(e);
}

int nanosleep(const struct timespec *time, struct timespec *left)
{
    int number = clock_nanosleep(CLOCK_REALTIME, 0, time, left);

    if (number == 0)
        return 0;
    errno = number;
    return -1;
}
