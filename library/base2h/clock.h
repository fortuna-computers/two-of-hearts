/* base2h: the clock. Full description: doc/developer/b2h-clock.md */
#ifndef BASE2H_CLOCK_H
#define BASE2H_CLOCK_H

#include <stdint.h>

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* Microseconds since 1970, UTC. */
Error b2h_clock_get(int64_t *time_us);

/* ERROR_BAD_REQUEST: before 1970 or after 9999. */
Error b2h_clock_set(int64_t time_us);

/* Microseconds since the computer started; never jumps. */
Error b2h_clock_uptime(int64_t *time_us);

#pragma GCC visibility pop

#endif
