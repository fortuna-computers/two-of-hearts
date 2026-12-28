/* For the tests with programs that must go on undisturbed: the kernel's side of calculate.c. */
#ifndef CALCULATION_H
#define CALCULATION_H

#include "running.h"

typedef struct {
    int calls, wanted; /* how many until it ends. 0: until `enough` */
    atomic_bool enough;
    atomic_int wrong;
} Calculation;

static inline long check_calculation(void *context, long number, const long args[6])
{
    Calculation *c = context;
    unsigned sum = 1;
    float fraction = 1;

    for (long i = 0; i < args[0]; i++) {
        sum = sum * 1103515245 + 12345;
        fraction = fraction / 2 + 1;
    }
    if (number != c->calls || (unsigned)args[1] != sum || args[2] != (long)(fraction * 1000000))
        atomic_fetch_add(&c->wrong, 1);
    c->calls++;
    if (c->wanted ? c->calls >= c->wanted : atomic_load(&c->enough))
        return 0;
    return 5 + c->calls % 7 * 3000;
}

#endif
