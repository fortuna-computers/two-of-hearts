/* base2h: how threads wait for each other inside the library: its one lock, limits, and who waits. */
#ifndef BASE2H_WAITING_H
#define BASE2H_WAITING_H

#include <stdbool.h>

#include "../res2h/res2h.h"

/* ---- The lock ---- */

void library_lock(void);
void library_unlock(void);

/* ---- Limits ---- */

typedef struct {
    uint32_t ms;
    int64_t end_us; /* in `uptime` of /dev/clock; only if ms is neither 0 nor FOREVER */
} Limit;

Error limit_start(Limit *limit, uint32_t ms);
uint32_t limit_left(const Limit *limit); /* in ms */

/* ---- Who waits ---- */

/* A thread that waits for something that another one knows, with a stream to wake it. Its memory and stream are kept for
 * the next. */
typedef struct Waiter Waiter;

/* With the lock. what: any address, the one given to waiters_wake. After OK, waiter_end must follow. */
Error waiter_begin(const void *what, Waiter **waiter);
void waiter_end(Waiter *waiter);

/* Without the lock, until waiters_wake. It may return for nothing, so look again. */
Error waiter_sleep(Waiter *waiter, uint32_t limit_ms);

/* With the lock. All that wait for it. Never waits, and asks for no memory. */
void waiters_wake(const void *what);

#endif
