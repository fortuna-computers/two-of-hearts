/* The threads that wait for a stream: for something to read, for room, for their turn, or for an open
 * to finish (open-wait.c; a database too). Only for
 * the resolver.
 *
 * No wake is lost, because a thread is in the list before it tries:
 *
 *     waits_begin(&waiter, items, count, limit_ms);
 *     do
 *         e = ...try, without waiting...;
 *     while (e == ERROR_NOTHING_NOW && (e = waits_sleep(&waiter)) == OK);
 *     waits_end(&waiter);
 *
 * Its lock is the innermost: these functions may be called with any other held, but waits_sleep. */
#ifndef WAITS_H
#define WAITS_H

#include "platform.h"
#include "resolver/resource.h"

/* One of the things that a thread waits for. */
typedef struct {
    const Resource *resource; /* only compared: it may be gone */
    const bool *turn;         /* the one that turn_take refused, or NULL */
    bool asks;                /* only asks whether it could, as res_wait: takes no bytes and gives no room */
} WaitItem;

/* On the stack of its thread. Only for waits.c. */
typedef struct Waiter Waiter;
struct Waiter {
    Thread *thread;
    WaitItem *items;
    int count;
    bool woken; /* since the last waits_sleep */
    bool over;  /* no more sleeping: the limit has passed */
    bool steady; /* never ERROR_INTERRUPTED. Set by who waits, after waits_begin */
    uint64_t start_us, end_us;
    Waiter *next;
};

void waits_init(void);

/* The items stay until waits_end, with their resource filled in. */
void waits_begin(Waiter *waiter, WaitItem *items, int count, uint32_t limit_ms);
void waits_end(Waiter *waiter);

/* OK: something happened, so try again. ERROR_TIME_LIMIT, ERROR_STOPPED, or ERROR_INTERRUPTED: a function of the
 * program must run first. With a limit of 0 it never sleeps; else only in a thread of thread_create. */
Error waits_sleep(Waiter *waiter);

/* Wakes those that wait for this resource. */
void waits_wake(const Resource *resource);

/* Takes the turn for this thread. False: another one has it, or was waiting for it before; then the
 * end of that turn wakes this waiter. item: the number of what it is for. One that can't wait doesn't
 * let those that only ask go first. */
bool turn_take(bool *turn, Waiter *waiter, int item);
void turn_end(bool *turn);

/* Whether this thread is between waits_begin and waits_end. It is only compared. */
bool waits_has(const Thread *thread);

/* The same, and since when. After parts_crashed it takes no lock, and *damaged says whether the list was
 * damaged before the thread was found. */
bool waits_since(const Thread *thread, uint64_t *since_us, bool *damaged);

/* stopped says whether the program of this thread is being stopped. It is asked before each sleep,
 * without locks; whoever stops a program wakes its thread afterwards. */
void waits_set_stopped(bool (*stopped)(void));

/* Its answer, for what goes on for long without sleeping. False without the function. */
bool waits_is_stopped(void);

/* The same for a function of the program that must run in this thread before it waits: interrupted says so, and
 * whoever asks for it wakes the thread afterwards. */
void waits_set_interrupted(bool (*interrupted)(void));

/* Whether this wait must end for it, for what goes on without sleeping. False once its limit has passed. */
bool waits_is_interrupted(const Waiter *waiter);

#endif
