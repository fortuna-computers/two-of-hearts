/* Calls that wait, and the signals of the POSIX library: inside core.1, for the DescriptorHooks. */
#ifndef C_WAITS_H
#define C_WAITS_H

#include <stdbool.h>
#include <stdint.h>

#include "error.h"

#pragma GCC visibility push(hidden)

/* Before the call. */
void wait_begins(void);

/* Sleeps. It doesn't return if the thread is cancelled. */
Error sleep_piece(uint32_t ms);

/* After a piece of a sleep, which gave this: whether the sleep ends now. */
bool sleep_was_interrupted(Error e);

#pragma GCC visibility pop

#endif
