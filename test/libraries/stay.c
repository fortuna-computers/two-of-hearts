#include "stay.h"

#include "../programs/position.h"
#include "../programs/program.h"

#define EXPORT __attribute__((visibility("default")))

extern const char __ehdr_start[];
extern const char __stop_spinning[];

static Gate *gate;

static __attribute__((noinline)) long call(long number, long a, long b, long c)
{
    return gate(number, a, b, c, 0, 0, 0);
}

/* As in ../programs/position.c. */
static __attribute__((noinline, section("spinning"))) void spin(void *calls)
{
    for (volatile unsigned count = 0;; count = count + 1)
        if (calls && count % 1000 == 0)
            call(CALL_NOW_AND_THEN, 0, 0, 0);
}

EXPORT void stay(void)
{
    const PositionPlaces places = {
        .base = (uintptr_t)__ehdr_start,
        .spin = (uintptr_t)spin,
        .spin_end = (uintptr_t)__stop_spinning,
        .call = (uintptr_t)call,
    };

    call(CALL_PLACES, (long)&places, 0, 0);
    spin(NULL);
}

EXPORT void stay_asleep(void)
{
    call(CALL_RES_WAIT, 0, 0, (long)FOREVER);
}

EXPORT int library_entry(Gate *kernel_gate, const void *start)
{
    (void)start;
    gate = kernel_gate;
    return 0;
}
