#include "resolver/waits.h"

#include <stdatomic.h>

#include "kernel.h"
#include "part.h"

#define MOST_WAITERS 10000 /* after a crash, when the list may be a circle */

static Lock waits_lock; /* covers the list, its waiters with their items, and all turns */
static Waiter *first;   /* the one that has waited longest */
static _Atomic(bool (*)(void)) is_stopped;
static _Atomic(bool (*)(void)) is_interrupted;

void waits_init(void)
{
    lock_init(&waits_lock);
}

void waits_set_stopped(bool (*stopped)(void))
{
    atomic_store(&is_stopped, stopped);
}

bool waits_is_stopped(void)
{
    bool (*stopped)(void) = atomic_load(&is_stopped);

    return stopped && stopped();
}

void waits_set_interrupted(bool (*interrupted)(void))
{
    atomic_store(&is_interrupted, interrupted);
}

bool waits_is_interrupted(const Waiter *waiter)
{
    bool (*interrupted)(void) = atomic_load(&is_interrupted);

    return !waiter->over && !waiter->steady && interrupted && interrupted();
}

/* ---- Waking. With the lock ---- */

static void wake(Waiter *w)
{
    w->woken = true;
    if (w->thread)
        thread_wake(w->thread);
}

static bool wants(const Waiter *w, const bool *turn, bool also_to_ask)
{
    for (int i = 0; i < w->count; i++)
        if (w->items[i].turn == turn && (also_to_ask || !w->items[i].asks))
            return true;
    return false;
}

static void wake_for_turn(const bool *turn)
{
    for (Waiter *w = first; w; w = w->next)
        if (wants(w, turn, true))
            wake(w);
}

void waits_wake(const Resource *resource)
{
    lock(&waits_lock);
    for (Waiter *w = first; w; w = w->next)
        for (int i = 0; i < w->count; i++)
            if (w->items[i].resource == resource) {
                wake(w);
                break;
            }
    unlock(&waits_lock);
}

/* ---- Turns ---- */

bool turn_take(bool *turn, Waiter *waiter, int item)
{
    lock(&waits_lock);
    bool taken = *turn;
    /* In order of arrival, or a thread that writes all the time would keep the others out. */
    /* Who can't wait would never pass one that only asks and hasn't run yet: two threads that each
     * ask and then read without waiting could so refuse each other for ever. */
    for (const Waiter *w = first; w != waiter && !taken; w = w->next)
        taken = wants(w, turn, !waiter->over);
    if (!taken)
        *turn = true;
    waiter->items[item].turn = taken ? turn : NULL;
    unlock(&waits_lock);
    return !taken;
}

void turn_end(bool *turn)
{
    lock(&waits_lock);
    *turn = false;
    wake_for_turn(turn);
    unlock(&waits_lock);
}

/* ---- Waiting ---- */

void waits_begin(Waiter *waiter, WaitItem *items, int count, uint32_t limit_ms)
{
    Waiter **last = &first;

    *waiter = (Waiter){ .thread = thread_self(), .items = items, .count = count,
                        .over = limit_ms == 0, .start_us = time_now_us(), .end_us = UINT64_MAX };
    if (limit_ms != FOREVER)
        waiter->end_us = waiter->start_us + (uint64_t)limit_ms * 1000;
    lock(&waits_lock);
    while (*last)
        last = &(*last)->next;
    *last = waiter;
    unlock(&waits_lock);
}

void waits_end(Waiter *waiter)
{
    Waiter **link = &first;

    lock(&waits_lock);
    while (*link != waiter)
        link = &(*link)->next;
    *link = waiter->next;
    /* Those behind it may have been refused only because of it. */
    for (int i = 0; i < waiter->count; i++)
        if (waiter->items[i].turn)
            wake_for_turn(waiter->items[i].turn);
    unlock(&waits_lock);
}

bool waits_since(const Thread *thread, uint64_t *since_us, bool *damaged)
{
    bool crashed = part_after_crash(); /* then whoever holds the lock may never run again */
    unsigned looked = 0;

    *damaged = false;
    if (!crashed)
        lock(&waits_lock);
    const Waiter *w = first;
    for (; w; w = w->next) {
        *damaged = crashed && (looked++ == MOST_WAITERS || !mem_accessible(w, sizeof *w, false));
        if (*damaged || w->thread == thread)
            break;
    }
    bool found = w && !*damaged;
    if (found)
        *since_us = w->start_us;
    if (!crashed)
        unlock(&waits_lock);
    return found;
}

bool waits_has(const Thread *thread)
{
    uint64_t since_us;
    bool damaged;

    return waits_since(thread, &since_us, &damaged);
}

static bool take_wake(Waiter *waiter)
{
    lock(&waits_lock);
    bool woken = waiter->woken;
    waiter->woken = false;
    unlock(&waits_lock);
    return woken;
}

/* For thread_sleep, rounded up: it must not end before the limit. */
static uint32_t time_left_ms(uint64_t end_us, uint64_t now)
{
    if (end_us == UINT64_MAX)
        return FOREVER;
    uint64_t ms = (end_us - now + 999) / 1000;
    return ms < FOREVER ? (uint32_t)ms : FOREVER - 1;
}

Error waits_sleep(Waiter *waiter)
{
    if (waiter->over)
        return ERROR_TIME_LIMIT;
    if (!waiter->thread)
        kernel_crash("a wait for a stream in a thread that thread_create didn't make");
    for (;;) {
        bool woken = take_wake(waiter);
        uint64_t now = time_now_us();

        if (waits_is_stopped())
            return ERROR_STOPPED;
        if (waits_is_interrupted(waiter)) /* before a try, which could take the message that interrupts */
            return ERROR_INTERRUPTED;
        /* Woken too late: one last try, or wakes that bring nothing would go beyond the limit. */
        waiter->over = now >= waiter->end_us;
        if (woken)
            return OK;
        if (waiter->over)
            return ERROR_TIME_LIMIT;
        thread_sleep(time_left_ms(waiter->end_us, now));
    }
}
