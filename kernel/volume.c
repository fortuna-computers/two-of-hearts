/* The clock of all file systems. */
#include "volume.h"

#include <stdatomic.h>

#define NO_CLOCK (INT64_C(1767225600) * 1000000) /* 2026-01-01 */

static int64_t (*_Atomic clock_now)(void);
static atomic_int zone; /* minutes east */

void volume_set_clock(int64_t (*now)(void), int minutes_east)
{
    atomic_store(&zone, minutes_east);
    atomic_store(&clock_now, now);
}

int64_t volume_now(void)
{
    int64_t (*now)(void) = atomic_load(&clock_now);

    return now ? now() : NO_CLOCK;
}

int volume_minutes_east(void)
{
    return atomic_load(&zone);
}
