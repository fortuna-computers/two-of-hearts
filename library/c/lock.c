/* The locks inside musl's functions. A thread that finds one taken sleeps and tries again, so a function of
 * process_on_signal must not use them: the thread that it interrupts may have the lock. The POSIX library knows when
 * that is so, by locks.h. */
#include "atomic.h"
#include "calls.h"
#include "features.h"
#include "lock.h"
#include "locks.h"

static void (*when_given_back)(void); /* NULL: nobody watches */
static volatile int of_main;          /* how many the main thread has, or is about to take */

void locks_watch(void (*given_back)(void))
{
    when_given_back = given_back;
}

bool main_has_locks(void)
{
    return of_main > 0;
}

static bool is_watched(void)
{
    return when_given_back && thread_number() == MAIN_THREAD;
}

void __lock(volatile int *lock)
{
    if (is_watched())
        of_main = of_main + 1;
    while (a_cas(lock, 0, 1) != 0)
        sleep_ms(1);
}

void __unlock(volatile int *lock)
{
    a_store(lock, 0);
    if (is_watched()) {
        of_main = of_main - 1;
        if (of_main == 0)
            when_given_back();
    }
}
