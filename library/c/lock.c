/* The locks inside musl's functions. A thread that finds one taken sleeps and tries again, so a function of
 * process_on_signal must not use them: the thread that it interrupts may have the lock. */
#include "atomic.h"
#include "calls.h"
#include "features.h"
#include "lock.h"

void __lock(volatile int *lock)
{
    while (a_cas(lock, 0, 1) != 0)
        sleep_ms(1);
}

void __unlock(volatile int *lock)
{
    a_store(lock, 0);
}
