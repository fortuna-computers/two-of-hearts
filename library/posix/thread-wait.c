/* posix.1: how threads wait for each other. All waits are one thing: a queue in the program's memory, and a stream for
 * each thread, which a byte wakes. The byte only says "look again"; whether the wait is over is in the Waiter. So one too
 * many does no harm. */
#include "threads.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "../base2h/clock.h"
#include "../base2h/log.h"

#define WAKE_BYTES 16
#define SECOND_US INT64_C(1000000)
#define LONGEST_US (INT64_MAX / 2)
#define LONGEST_MS (30 * 60 * 1000)
#define DATE_PIECE_MS 1000 /* when the date is set, who waits for one sees it within this */

static volatile int lock[1];

void guard(void)
{
    __lock(lock);
}

void unguard(void)
{
    __unlock(lock);
}

_Noreturn void threads_give_up(const char *why)
{
    b2h_log(why);
    abort();
}

/* ---- Until when ---- */

bool until_time(Until *until, clockid_t clock, const struct timespec *time)
{
    if (time->tv_nsec < 0 || time->tv_nsec >= 1000000000)
        return false;
    until->clock = clock;
    if (time->tv_sec < 0)
        until->end_us = 0;
    else if (time->tv_sec >= LONGEST_US / SECOND_US)
        until->end_us = LONGEST_US;
    else
        until->end_us = time->tv_sec * SECOND_US + (time->tv_nsec + 999) / 1000;
    return true;
}

uint32_t piece_of(const Until *until)
{
    int64_t now = 0;

    if (!until)
        return FOREVER;

    const bool is_date = until->clock == CLOCK_REALTIME;
    const int64_t most = is_date ? DATE_PIECE_MS : LONGEST_MS;

    if ((is_date ? b2h_clock_get(&now) : b2h_clock_uptime(&now)) != OK)
        threads_give_up("a thread that waits can't read the clock");

    const int64_t left = (until->end_us - now + 999) / 1000;

    return until->end_us <= now ? 0 : (uint32_t)(left < most ? left : most);
}

/* ---- Who waits ---- */

/* In this program's own `shared`, already without its name there. */
bool make_wake(PosixThread *thread)
{
    static unsigned made;
    const StreamOptions small = { .queue = WAKE_BYTES };
    char path[60];

    if (thread->wake)
        return true;
    snprintf(path, sizeof path, "/proc/%d/shared/posix-thread-%u", (int)getpid(),
             __atomic_fetch_add(&made, 1, __ATOMIC_RELAXED));
    if (res2h_create_stream(path, &small) != OK)
        return false;
    if (res2h_stream_open(path, OPEN_WRITE, &thread->wake, 0) != OK)
        thread->wake = NULL;
    res2h_remove(path);
    return thread->wake;
}

PosixThread *ready_to_wait(void)
{
    PosixThread *own = own_thread();

    if (!make_wake(own)) /* only of the main thread before any other, or of one that isn't of pthread_create */
        threads_give_up("no memory for a thread to wait");
    return own;
}

static void write_byte(Stream *stream)
{
    while (res2h_stream_write(stream, "", 1, NULL, 0) == ERROR_INTERRUPTED) /* full: it wakes anyway */
        ;
}

void wake_thread(PosixThread *thread)
{
    if (thread->wake)
        write_byte(thread->wake);
}

void forget_wakes(PosixThread *own)
{
    char bytes[WAKE_BYTES];

    res2h_stream_read(own->wake, bytes, sizeof bytes, NULL, 0);
}

void enter_queue(Waiter *waiter, PosixThread *own, Queue *queue)
{
    *waiter = (Waiter){ .thread = own, .queue = queue };
    if (queue->last)
        queue->last->next = waiter;
    else
        queue->first = waiter;
    queue->last = waiter;
}

static void leave_queue(Waiter *waiter)
{
    Queue *queue = waiter->queue;
    Waiter *before = NULL;

    for (Waiter *w = queue->first; w != waiter; w = w->next)
        before = w;
    if (before)
        before->next = waiter->next;
    else
        queue->first = waiter->next;
    if (queue->last == waiter)
        queue->last = before;
}

Waiter *take_first(Queue *queue)
{
    Waiter *waiter = queue->first;

    if (waiter)
        leave_queue(waiter);
    return waiter;
}

/* The Waiter may be gone as soon as it says so, and the thread as soon as the guard is given back. */
void wake(Waiter *waiter)
{
    if (!waiter)
        return;

    Stream *stream = waiter->thread->wake;

    __atomic_store_n(&waiter->woken, 1, __ATOMIC_RELEASE);
    write_byte(stream);
}

void wake_all(Queue *queue)
{
    while (queue->first)
        wake(take_first(queue));
}

static bool is_woken(const Waiter *waiter)
{
    return __atomic_load_n(&waiter->woken, __ATOMIC_ACQUIRE);
}

/* false: somebody was faster, and has woken it. */
static bool give_up_waiting(Waiter *waiter)
{
    guard();

    const bool still = !is_woken(waiter);

    if (still)
        leave_queue(waiter);
    unguard();
    return still;
}

/* What else than its end or its limit ends this wait now. 0: nothing. */
static int other_end(const PosixThread *own, int ends_by)
{
    if (ends_by & ENDS_BY_CANCEL && cancel_is_due(own))
        return ECANCELED;
    return ends_by & ENDS_BY_SIGNAL && !signals_repeat_wait() ? EINTR : 0;
}

int wait_in_queue(Waiter *waiter, const Until *until, int ends_by)
{
    PosixThread *own = waiter->thread;
    char bytes[WAKE_BYTES];
    int result = 0;

    check_stack(own);
    own->waits++;
    while (!is_woken(waiter)) {
        const int other = other_end(own, ends_by);
        const uint32_t piece = other ? 0 : piece_of(until);

        if (piece == 0) {
            result = !give_up_waiting(waiter) ? 0 : other ? other : ETIMEDOUT;
            break;
        }

        const Error e = res2h_stream_read(own->wake, bytes, sizeof bytes, NULL, piece);

        if (e != OK && e != ERROR_TIME_LIMIT && e != ERROR_INTERRUPTED)
            threads_give_up("a thread can't wait");
    }
    if (--own->waits > 0) /* this was in a signal's function, and may have read the byte of the wait outside of it */
        write_byte(own->wake);
    return result;
}
