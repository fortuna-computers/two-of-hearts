/* base2h: threads of this program, and locks for them. The kernel has no call that waits for a thread, so each one says
 * here that it has ended. */
#include "thread.h"

#include <stdbool.h>
#include <stdlib.h>

#include "calls.h"
#include "own.h"
#include "signals.h"
#include "waiting.h"

#define LEAVING_MS 100 /* what a thread that has ended may take to give back its stack */

/* ---- The threads ---- */

typedef struct Record Record;
struct Record {
    Record *next;
    void (*run)(void *);
    void *data;
    int number;
    bool ended;
};

/* All of these with library_lock. */
static Record *records;   /* those whose end wasn't given yet */
static Record *spare;     /* never freed, since a wait in the function of b2h_signal_on can't call free */
static bool ended_lately; /* so a stack may be about to come back */

static void thread_main(void *arg)
{
    Record *record = arg;

    library_lock(); /* until b2h_thread_start has written the number */
    library_unlock();
    record->run(record->data);

    library_lock();
    record->ended = true;
    ended_lately = true;
    waiters_wake(record);
    library_unlock(); /* from here on the record may be of another thread */
}

static void give_spare(Record *record)
{
    record->next = spare;
    spare = record;
}

static Record *new_record(void)
{
    library_lock();

    Record *record = spare;

    if (record)
        spare = record->next;
    library_unlock();
    if (!record) {
        memory_lock();
        record = malloc(sizeof *record);
        memory_unlock();
    }
    return record;
}

static Error start(Record *record, int *number)
{
    library_lock();

    Error e = thread_start(NULL, thread_main, record, 0, &record->number);

    if (e == OK) {
        record->next = records;
        records = record;
        if (number)
            *number = record->number;
    }
    library_unlock();
    return e;
}

static bool may_get_a_stack(void)
{
    library_lock();

    bool may = ended_lately;

    library_unlock();
    return may;
}

Error b2h_thread_start(void (*run)(void *), void *data, int *number)
{
    if (!run)
        return ERROR_BAD_REQUEST;

    Record *record = new_record();

    if (!record)
        return ERROR_NO_MEMORY;
    *record = (Record){ .run = run, .data = data };

    Error e = start(record, number);

    for (int ms = 0; e == ERROR_NO_MEMORY && ms < LEAVING_MS && may_get_a_stack(); ms++) {
        sleep_ms(1);
        e = start(record, number);
    }
    if (e == OK)
        return OK;
    library_lock();
    give_spare(record);
    if (e == ERROR_NO_MEMORY)
        ended_lately = false; /* the next one fails at once, unless another ends */
    library_unlock();
    return e;
}

static Record **find(int number)
{
    Record **at = &records;

    while (*at && (*at)->number != number)
        at = &(*at)->next;
    return at;
}

/* With the lock, which it gives back meanwhile. OK: look again. */
static Error wait_for_end(const Record *record, uint32_t limit_ms)
{
    Waiter *waiter = waiter_begin(record);
    Error e;

    library_unlock();
    e = waiter ? waiter_sleep(waiter, NULL, limit_ms) : waiter_create();
    library_lock();
    if (waiter)
        waiter_end(waiter);
    return waiter && (e == ERROR_TIME_LIMIT || e == ERROR_INTERRUPTED) ? OK : e;
}

Error b2h_thread_wait(int number, uint32_t limit_ms)
{
    const bool in_main = thread_number() == MAIN_THREAD;
    const unsigned before = signal_function_runs();
    Limit limit;

    if (number == thread_number())
        return ERROR_BAD_REQUEST;

    Error e = limit_start(&limit, in_signal_function() ? 0 : limit_ms);

    library_lock();
    while (e == OK) {
        Record **at = find(number), *record = *at; /* again each time: another thread may have taken it */
        uint32_t left;

        if (!record) {
            e = ERROR_NOT_FOUND;
        } else if (record->ended) {
            *at = record->next;
            give_spare(record);
            break;
        } else if (in_main && limit_ms != 0 && signal_function_runs() != before) {
            e = ERROR_INTERRUPTED;
        } else if ((left = limit_left(&limit)) == 0) {
            e = ERROR_TIME_LIMIT;
        } else {
            e = wait_for_end(record, left);
        }
    }
    library_unlock();
    return e;
}

/* ---- Locks ---- */

Error b2h_lock_create(Block **lock)
{
    memory_lock();

    Error e = create_unnamed_block(0, lock);

    memory_unlock();
    return e;
}
