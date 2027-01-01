/* base2h: how threads wait for each other inside the library. */
#include "waiting.h"

#include <stdlib.h>

#include "calls.h"
#include "own.h"

/* ---- The lock ---- */

static bool taken;

void library_lock(void)
{
    while (__atomic_exchange_n(&taken, true, __ATOMIC_ACQUIRE))
        sleep_ms(1);
}

void library_unlock(void)
{
    __atomic_store_n(&taken, false, __ATOMIC_RELEASE);
}

/* ---- Limits ---- */

static Error uptime(int64_t *us)
{
    static Database *kept; /* stays open */
    Database *clock = __atomic_load_n(&kept, __ATOMIC_ACQUIRE);

    if (!clock) {
        Database *first = NULL;
        Error e = res2h_db_open("/dev/clock", OPEN_READ, &clock, NULL, 0);

        if (e != OK)
            return e;
        if (!__atomic_compare_exchange_n(&kept, &first, clock, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            res2h_db_close(clock); /* another thread was faster */
            clock = first;
        }
    }
    return res2h_db_get_int(clock, "uptime", us);
}

Error limit_start(Limit *limit, uint32_t ms)
{
    *limit = (Limit){ .ms = ms };
    if (ms == 0 || ms == FOREVER)
        return OK;

    Error e = uptime(&limit->end_us);

    limit->end_us += (int64_t)ms * 1000;
    return e;
}

uint32_t limit_left(const Limit *limit)
{
    int64_t now;

    if (limit->ms == 0 || limit->ms == FOREVER)
        return limit->ms;
    if (uptime(&now) != OK || now >= limit->end_us)
        return 0;
    return (uint32_t)((limit->end_us - now + 999) / 1000);
}

/* ---- Who waits ---- */

struct Waiter {
    Waiter *next;
    Stream *stream;
    const void *what; /* NULL: it doesn't wait */
};

static Waiter *waiters; /* never freed */

static Waiter *find_free(void)
{
    for (Waiter *w = waiters; w; w = w->next)
        if (!w->what)
            return w;
    return NULL;
}

Error waiter_begin(const void *what, Waiter **waiter)
{
    const StreamOptions small = { .queue = 16 };
    Waiter *w = find_free();

    if (!w) {
        w = malloc(sizeof *w);
        if (!w)
            return ERROR_NO_MEMORY;

        Error e = create_unnamed(&small, &w->stream, NULL);

        if (e != OK) {
            free(w);
            return e;
        }
        w->next = waiters;
        waiters = w;
    }
    w->what = what;
    *waiter = w;
    return OK;
}

void waiter_end(Waiter *waiter)
{
    waiter->what = NULL;
}

Error waiter_sleep(Waiter *waiter, uint32_t limit_ms)
{
    char bytes[16];

    return res2h_stream_read(waiter->stream, bytes, sizeof bytes, NULL, limit_ms);
}

void waiters_wake(const void *what)
{
    for (Waiter *w = waiters; w; w = w->next)
        if (w->what == what)
            res2h_stream_write(w->stream, "", 1, NULL, 0); /* full: it will wake anyway */
}
