#include "clock.h"

#include <stdatomic.h>

#define NO_CLOCK (INT64_C(1767225600) * 1000000) /* 2026-01-01 */

static int64_t (*_Atomic get_now)(void);
static atomic_int zone; /* minutes east */

void clock_set(int64_t (*now)(void), int minutes_east)
{
    atomic_store(&zone, minutes_east);
    atomic_store(&get_now, now);
}

int64_t clock_now(void)
{
    int64_t (*now)(void) = atomic_load(&get_now);

    return now ? now() : NO_CLOCK;
}

int clock_minutes_east(void)
{
    return atomic_load(&zone);
}
