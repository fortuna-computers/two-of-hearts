/* The locks of lock.c, for the signals of the POSIX library: a function that interrupts the main thread can't wait for a
 * lock that this same thread has. */
#ifndef C_LOCKS_H
#define C_LOCKS_H

#include <stdbool.h>

#define MAIN_THREAD 1 /* of thread_number */

/* From now on main_has_locks knows, and given_back runs in the main thread each time that it has given back its last
 * one. Call it in the main thread, which has none then. Without this, locks cost less. */
void locks_watch(void (*given_back)(void));

/* Only in the main thread. */
bool main_has_locks(void);

#endif
