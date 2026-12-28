/* The date and time, for what keeps files. Full description: doc/internals/clock.md */
#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>

/* now gives microseconds since 1970, UTC. minutes_east: the time zone, for the dates on cards. */
void clock_set(int64_t (*now)(void), int minutes_east);

/* Until clock_set is called, it is always 2026-01-01. */
int64_t clock_now(void);
int clock_minutes_east(void);

#endif
