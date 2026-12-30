/* What position.c and the kernel's test tell each other. */
#ifndef POSITION_H
#define POSITION_H

#include <stddef.h>
#include <stdint.h>

/* Addresses in the program. The first one is where position 0 of its file is. */
typedef struct {
    uintptr_t base;
    uintptr_t spin, spin_end; /* a function that never ends: its start and its end */
    uintptr_t fill, fill_end; /* the same, for one that calls a function outside the program all the time */
    uintptr_t call;           /* the function through which it calls the kernel */
} PositionPlaces;

/* A function of the kernel's side, as memset. */
typedef void *FillFunction(void *to, int byte, size_t size);

#define FILL_SIZE 65536

/* Its calls. */
enum {
    CALL_PLACES = 1, /* its PositionPlaces. The answer: a FillFunction to call for ever, or 0 to spin */
    CALL_NOW_AND_THEN, /* only from spin, if its data isn't NULL */
};

#endif
