/* The date and time, for what keeps files. Full description: doc/internals/clock.md */
#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>

/* 2026-01-01, for as long as nobody knows the time. */
#define CLOCK_UNKNOWN (INT64_C(1767225600) * 1000000)

/* now gives microseconds since 1970, UTC; it may be called with any lock held. NULL: always
 * CLOCK_UNKNOWN, as before the first call. */
void clock_set_source(int64_t (*now)(void));

/* The time zone, for the dates on cards. UTC before the first call. */
void clock_set_zone(int minutes_east);

int64_t clock_now(void);
int clock_minutes_east(void);

#endif
