/* The locks inside musl's functions. Until 8.2.2 they do nothing: a program must not use atexit in two threads at
 * once. */
#include "features.h"
#include "lock.h"

void __lock(volatile int *lock)
{
    (void)lock;
}

void __unlock(volatile int *lock)
{
    (void)lock;
}
