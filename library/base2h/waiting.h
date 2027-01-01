/* base2h: how threads wait for each other inside the library: its locks, limits, and who waits. */
#ifndef BASE2H_WAITING_H
#define BASE2H_WAITING_H

#include <stdbool.h>

#include "../res2h/res2h.h"

#define MAIN_THREAD 1

/* ---- The two locks ---- */

/* The function of b2h_signal_on never runs while the main thread has one of them, but when it gives back the last. So
 * a function that leaves by longjmp leaves nothing locked. */
bool main_has_lock(void);

/* Of what the library knows. Whoever has it must not use malloc: the function needs this lock, and the main thread
 * that it interrupted may be inside malloc. */
void library_lock(void);
void library_unlock(void);

/* For malloc and for creating streams. Never in the function, nor by who has the other one. */
void memory_lock(void);
void memory_unlock(void);

/* ---- Limits ---- */

typedef struct {
    uint32_t ms;
    int64_t end_us; /* in `uptime` of /dev/clock; only if ms is neither 0 nor FOREVER */
} Limit;

Error limit_start(Limit *limit, uint32_t ms);
uint32_t limit_left(const Limit *limit); /* in ms */

/* ---- Who waits ---- */

/* A thread that waits for something that another one knows, with a stream to wake it. Its memory and stream are kept for
 * the next: the main thread may leave its wait by longjmp, and then finds its own again. */
typedef struct Waiter Waiter;

/* With the library's lock. what: any address, the one given to waiters_wake. waiter_end must follow. NULL: there is none
 * free, so give the lock back, call waiter_create and try again. */
Waiter *waiter_begin(const void *what);
void waiter_end(Waiter *waiter);

/* Without a lock. One more. */
Error waiter_create(void);

/* Without a lock. Until waiters_wake, or until `also`, which can be NULL, has something to read. It may return for
 * nothing, so look again. */
Error waiter_sleep(Waiter *waiter, Stream *also, uint32_t limit_ms);

/* With the library's lock. All that wait for it. Never waits, and asks for no memory. */
void waiters_wake(const void *what);

#endif
