/* posix.1: the one timer of a program, which sends SIGALRM. The kernel has none for programs, so a thread sleeps until
 * the time. It starts when a timer is first set, and stays. */
#include <sys/time.h>
#include <unistd.h>

#include "signals.h"
#include "start.h"

#include "../base2h/clock.h"
#include "../base2h/log.h"
#include "../base2h/process.h"
#include "../base2h/signal.h"
#include "../base2h/thread.h"
#include "calls.h"

#define SECOND_US INT64_C(1000000)
#define LONGEST_SECONDS (INT64_MAX / SECOND_US / 4) /* so that adding the time now doesn't overflow */
#define TRY_AGAIN_MS 50 /* while this program has too many messages that it didn't read */

typedef struct {
    int64_t end_us;      /* in the time since the computer started. 0: it isn't set */
    int64_t interval_us; /* 0: only once */
} Timer;

/* With the lock. */
static volatile int lock[1];
static Timer timer;

/* A byte in this pipe wakes the thread. */
static Stream *wakes, *waker;

static int64_t now_us(void)
{
    int64_t now = 0;

    b2h_clock_uptime(&now);
    return now;
}

/* ---- The thread ---- */

/* If its time is over, sets it for the next one. Otherwise, in *left_ms, how long it still takes. */
static bool take_end(uint32_t *left_ms)
{
    bool is_over = false;

    *left_ms = FOREVER;
    __lock(lock);
    if (timer.end_us) {
        const int64_t now = now_us(), left = timer.end_us - now;

        if (left <= 0) {
            is_over = true;
            if (timer.interval_us) /* those that passed meanwhile are lost, as in Linux */
                timer.end_us += (-left / timer.interval_us + 1) * timer.interval_us;
            else
                timer.end_us = 0;
        } else {
            *left_ms = left / 1000 >= INT32_MAX ? INT32_MAX : (uint32_t)((left + 999) / 1000);
        }
    }
    __unlock(lock);
    return is_over;
}

/* As a message, and not by `kill`, which would run the function in this thread. */
static void send_alarm(void)
{
    char name[SIGNAL_NAME_SIZE];

    signal_name(SIGALRM, name);
    while (b2h_signal_send(getpid(), name) == ERROR_TIME_LIMIT)
        sleep_ms(TRY_AGAIN_MS);
}

static void run_timer(void *data)
{
    uint32_t left_ms;
    char bytes[16];

    (void)data;
    for (;;)
        if (take_end(&left_ms))
            send_alarm();
        else
            res2h_stream_read(wakes, bytes, sizeof bytes, NULL, left_ms);
}

static Error start_thread(void)
{
    Error e = wakes ? OK : b2h_pipe_create(&wakes, &waker);

    return e == OK ? b2h_thread_start(run_timer, NULL, NULL) : e;
}

/* 0, or -1 and errno. */
static int need_thread(void)
{
    static volatile int starting[1]; /* held while the thread starts, so that there is only one */
    static bool started;
    Error e = OK;

    __lock(starting);
    if (!started) {
        e = start_thread();
        started = e == OK;
    }
    __unlock(starting);
    if (e == OK)
        return 0;
    b2h_log("no thread for alarm and setitimer: no memory");
    return failed(ENOMEM);
}

/* ---- Setting it ---- */

static Timer get_timer(void)
{
    __lock(lock);

    const Timer now = timer;

    __unlock(lock);
    return now;
}

/* 0: it isn't set. One whose signal is just being sent has still a moment. */
static int64_t left_of(const Timer *t)
{
    if (!t->end_us)
        return 0;

    const int64_t left = t->end_us - now_us();

    return left > 0 ? left : 1;
}

static struct timeval from_us(int64_t us)
{
    return (struct timeval){ .tv_sec = us / SECOND_US, .tv_usec = us % SECOND_US };
}

static void fill_in(struct itimerval *to, const Timer *t)
{
    to->it_value = from_us(left_of(t));
    to->it_interval = from_us(t->end_us ? t->interval_us : 0);
}

/* value_us 0: stops it. 0, or -1 and errno. before can be NULL. */
static int set_timer(int64_t value_us, int64_t interval_us, struct itimerval *before)
{
    if (value_us && (signals_listen() < 0 || need_thread() < 0))
        return -1;

    const Timer new = { value_us ? now_us() + value_us : 0, interval_us };

    __lock(lock);

    const Timer old = timer;

    timer = new;
    __unlock(lock);
    if (waker)
        res2h_stream_write(waker, "", 1, NULL, 0); /* full: it wakes anyway */
    if (before)
        fill_in(before, &old);
    return 0;
}

/* false: it isn't a time. */
static bool to_us(const struct timeval *time, int64_t *us)
{
    if (time->tv_sec < 0 || time->tv_usec < 0 || time->tv_usec >= SECOND_US)
        return false;
    *us = (time->tv_sec < LONGEST_SECONDS ? time->tv_sec : LONGEST_SECONDS) * SECOND_US + time->tv_usec;
    return true;
}

/* ---- What programs call ---- */

PUBLIC int setitimer(int which, const struct itimerval *restrict wanted, struct itimerval *restrict before)
{
    int64_t value_us, interval_us;

    if (which != ITIMER_REAL || !to_us(&wanted->it_value, &value_us) || !to_us(&wanted->it_interval, &interval_us))
        return failed(EINVAL);
    if (in_child_lines()) /* it would be this program's, and the new one has none */
        return failed(EINVAL);
    return set_timer(value_us, interval_us, before);
}

PUBLIC int getitimer(int which, struct itimerval *now)
{
    if (which != ITIMER_REAL)
        return failed(EINVAL);

    const Timer t = get_timer();

    fill_in(now, &t);
    return 0;
}

/* It has no way to tell an error, so the log does. */
PUBLIC unsigned alarm(unsigned seconds)
{
    const struct itimerval wanted = { .it_value.tv_sec = seconds };
    struct itimerval before = { 0 };
    const int kept_errno = errno;

    if (in_child_lines()) {
        if (seconds)
            b2h_log("alarm between vfork and exec does nothing: a new program has no alarm");
        return 0;
    }
    if (setitimer(ITIMER_REAL, &wanted, &before) < 0) {
        b2h_log(errno == ENOMEM ? "alarm does nothing: no memory"
                                : "alarm does nothing: the first time must be in the main thread");
        errno = kept_errno;
        return 0;
    }
    /* As Linux rounds it: 0 would say that there was none. */
    return (unsigned)before.it_value.tv_sec +
           (before.it_value.tv_usec >= SECOND_US / 2 || (before.it_value.tv_sec == 0 && before.it_value.tv_usec > 0));
}

PUBLIC unsigned ualarm(unsigned value_us, unsigned interval_us)
{
    const struct itimerval wanted = { .it_value = from_us(value_us), .it_interval = from_us(interval_us) };
    struct itimerval before;

    if (setitimer(ITIMER_REAL, &wanted, &before) < 0)
        return (unsigned)-1;
    return (unsigned)(before.it_value.tv_sec * SECOND_US + before.it_value.tv_usec);
}
