/* base2h: how threads wait for each other inside the library. */
#include "waiting.h"

#include <stdlib.h>

#include "calls.h"
#include "own.h"
#include "signals.h"

/* ---- The two locks ---- */

/* The number of the thread that has it; 0: free. */
static int library_holder, memory_holder;

static void take(int *holder)
{
    int self = thread_number(), nobody = 0;

    while (!__atomic_compare_exchange_n(holder, &nobody, self, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        nobody = 0;
        sleep_ms(1);
    }
}

static void give_back(int *holder)
{
    bool in_main = __atomic_load_n(holder, __ATOMIC_RELAXED) == MAIN_THREAD;

    __atomic_store_n(holder, 0, __ATOMIC_SEQ_CST);
    if (in_main && !main_has_lock())
        signals_deliver_late();
}

bool main_has_lock(void)
{
    return __atomic_load_n(&library_holder, __ATOMIC_RELAXED) == MAIN_THREAD ||
           __atomic_load_n(&memory_holder, __ATOMIC_RELAXED) == MAIN_THREAD;
}

void library_lock(void)
{
    take(&library_holder);
}

void library_unlock(void)
{
    give_back(&library_holder);
}

void memory_lock(void)
{
    take(&memory_holder);
}

void memory_unlock(void)
{
    give_back(&memory_holder);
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
    int thread;       /* the last that used it */
};

static Waiter *waiters; /* never freed */

/* Its own one first: a wait of the main thread that was left by longjmp never gave it back. */
static Waiter *find_waiter(int thread)
{
    Waiter *free_one = NULL;

    for (Waiter *w = waiters; w; w = w->next) {
        if (w->thread == thread)
            return w;
        if (!w->what && w->thread != MAIN_THREAD)
            free_one = w;
    }
    return free_one;
}

Waiter *waiter_begin(const void *what)
{
    int thread = thread_number();
    Waiter *w = find_waiter(thread);

    if (w) {
        w->what = what;
        w->thread = thread;
    }
    return w;
}

Error waiter_create(void)
{
    const StreamOptions small = { .queue = 16 };

    memory_lock();

    Waiter *w = malloc(sizeof *w);
    Error e = w ? create_unnamed(&small, &w->stream, NULL) : ERROR_NO_MEMORY;

    if (e == OK) {
        w->what = NULL;
        w->thread = thread_number();
        library_lock();
        w->next = waiters;
        waiters = w;
        library_unlock();
    } else {
        free(w);
    }
    memory_unlock();
    return e;
}

void waiter_end(Waiter *waiter)
{
    waiter->what = NULL;
}

Error waiter_sleep(Waiter *waiter, Stream *also, uint32_t limit_ms)
{
    char bytes[16];

    if (!also)
        return res2h_stream_read(waiter->stream, bytes, sizeof bytes, NULL, limit_ms);

    Wait waits[] = { { HANDLE(also), WAIT_READ, false }, { HANDLE(waiter->stream), WAIT_READ, false } };
    Error e = res2h_wait(waits, 2, limit_ms);

    if (e == OK && waits[1].ready)
        res2h_stream_read(waiter->stream, bytes, sizeof bytes, NULL, 0);
    return e;
}

void waiters_wake(const void *what)
{
    for (Waiter *w = waiters; w; w = w->next)
        if (w->what == what)
            res2h_stream_write(w->stream, "", 1, NULL, 0); /* full: it will wake anyway */
}
