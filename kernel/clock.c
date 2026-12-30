#include "clock.h"

#include <stdatomic.h>

static int64_t (*_Atomic get_now)(void);
static atomic_int zone; /* minutes east */

void clock_set_source(int64_t (*now)(void))
{
    atomic_store(&get_now, now);
}

void clock_set_zone(int minutes_east)
{
    atomic_store(&zone, minutes_east);
}

int64_t clock_now(void)
{
    int64_t (*now)(void) = atomic_load(&get_now);

    return now ? now() : CLOCK_UNKNOWN;
}

int clock_minutes_east(void)
{
    return atomic_load(&zone);
}
