#include "resolver/waits.h"

#include <stdatomic.h>

#include "kernel.h"

static Lock waits_lock; /* covers the list, its waiters with their items, and all turns */
static Waiter *first;   /* the one that has waited longest */
static _Atomic(bool (*)(void)) is_stopped;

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

/* ---- Waking. With the lock ---- */

static void wake(Waiter *w)
{
    w->woken = true;
    if (w->thread)
        thread_wake(w->thread);
}

static bool wants(const Waiter *w, const bool *turn)
{
    for (int i = 0; i < w->count; i++)
        if (w->items[i].turn == turn)
            return true;
    return false;
}

static void wake_for_turn(const bool *turn)
{
    for (Waiter *w = first; w; w = w->next)
        if (wants(w, turn))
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
    for (const Waiter *w = first; w != waiter && !taken; w = w->next)
        taken = wants(w, turn);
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
                        .over = limit_ms == 0, .end_us = UINT64_MAX };
    if (limit_ms != FOREVER)
        waiter->end_us = time_now_us() + (uint64_t)limit_ms * 1000;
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

bool waits_has(const Thread *thread)
{
    lock(&waits_lock);
    const Waiter *w = first;
    while (w && w->thread != thread)
        w = w->next;
    unlock(&waits_lock);
    return w;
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
        /* Woken too late: one last try, or wakes that bring nothing would go beyond the limit. */
        waiter->over = now >= waiter->end_us;
        if (woken)
            return OK;
        if (waiter->over)
            return ERROR_TIME_LIMIT;
        thread_sleep(time_left_ms(waiter->end_us, now));
    }
}
