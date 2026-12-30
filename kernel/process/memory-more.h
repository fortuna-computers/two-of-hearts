/* The memory that a program asks for while it runs, in pieces, each twice as large as the last one. Only
 * for this folder, and the tests. */
#ifndef MEMORY_MORE_H
#define MEMORY_MORE_H

#include <stddef.h>

#include "error.h"
#include "process.h"

typedef struct Process Process;
typedef struct MemoryPiece MemoryPiece;

/* Only memory-more.c looks inside. All zeros: none. */
typedef struct {
    MemoryPiece *last; /* the newest */
} MemoryPieces;

void memory_more_init(void);

/* The next piece, all zeros, which the program may use until its end. Smaller if there isn't that much, or
 * memory_limit doesn't allow it. ERROR_NO_MEMORY: not even PROGRAM_MEMORY_FIRST, or, with memory
 * protection, no area left; then the other two don't change. In any thread, while the program runs. */
Error process_memory_more(Process *process, void **address, size_t *size);

/* How many it has, and their bytes. */
LookResult memory_more_look(const Process *process, size_t *pieces, size_t *bytes);

/* Once none of its threads runs its code any more. */
void process_memory_free(Process *process);

#endif
