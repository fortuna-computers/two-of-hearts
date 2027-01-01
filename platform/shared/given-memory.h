/* The memory that a program was given besides its own (code_add_memory): a list in each Code. Changes
 * are one at a time, which the caller sees to. given_owns takes no lock and may come at any moment, even
 * in the middle of a change. */
#ifndef GIVEN_MEMORY_H
#define GIVEN_MEMORY_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

typedef struct GivenPiece GivenPiece;
struct GivenPiece {
    atomic_uintptr_t start, end; /* both 0: free, to be used again */
    atomic_bool write;
    unsigned times; /* how many times it was given; 0: free */
    int index;      /* its place in the list, from 0 */
    GivenPiece *next;
};

/* All zeros: empty. */
typedef struct {
    _Atomic(GivenPiece *) first;
} GivenList;

/* The same start again counts once more; then it may be written if any of the times said so, and has the largest of the
 * sizes, until the last time is removed: a picture of the screen keeps its address when its size changes.
 * ERROR_NO_MEMORY: also if there are `most` already. */
Error given_add(GivenList *list, const void *start, size_t size, bool write, int most,
                GivenPiece **piece);

/* Its index if this was the last time, or -1. One that wasn't given is a kernel crash. */
int given_remove(GivenList *list, const void *start);

/* Are all these bytes in one piece, which may be written if write? */
bool given_owns(GivenList *list, uintptr_t p, size_t size, bool write);

/* Forgets all, when nobody uses the list any more. */
void given_free(GivenList *list);

#endif
