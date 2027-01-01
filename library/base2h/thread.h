/* base2h: threads of this program, and locks for them. Full description: doc/developer/b2h-thread.md
 * Any thread may use these. */
#ifndef BASE2H_THREAD_H
#define BASE2H_THREAD_H

#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Block, FOREVER */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* Runs run(data) in a new thread, which ends when that returns. What data points to must last as long as it is used.
 * number can be NULL; it is written before run begins. ERROR_NO_MEMORY: also too many threads. */
Error b2h_thread_start(void (*run)(void *), void *data, int *number);

/* Until this thread has ended. Each end is given once. ERROR_NOT_FOUND: given already, or not started by
 * b2h_thread_start. ERROR_BAD_REQUEST: the thread that calls. ERROR_INTERRUPTED: the function of b2h_signal_on ran, in
 * the main thread. */
Error b2h_thread_wait(int number, uint32_t limit_ms);

/* Without a path, so only for the threads of this program. res2h_lock(HANDLE(lock), ...) takes it, res2h_unlock gives it
 * back, and res2h_block_close closes it. */
Error b2h_lock_create(Block **lock);

#pragma GCC visibility pop

#endif
