/* A position goes to the kernel in two halves, the low one first: doc/internals/calls.md. */
#ifndef RES2H_POSITION_H
#define RES2H_POSITION_H

#include <stdint.h>

static inline long low_half(uint64_t position)
{
    return (long)(uint32_t)position;
}

static inline long high_half(uint64_t position)
{
    return (long)(uint32_t)(position >> 32);
}

#endif
