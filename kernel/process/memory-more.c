#include "memory-more.h"

#include <string.h>

#include "look.h"
#include "platform.h"
#include "platform_limits.h"
#include "process_internal.h"
#include "resolver/mapping.h"

struct MemoryPiece {
    MemoryPiece *next;
    void *start;
    size_t size;
};

static Lock pieces_lock; /* covers the lists of all programs */

void memory_more_init(void)
{
    lock_init(&pieces_lock);
}

static size_t next_size(const Process *process)
{
    lock(&pieces_lock);
    const MemoryPiece *last = process->pieces.last;
    size_t size = last ? last->size * 2 : PROGRAM_MEMORY_FIRST;
    unlock(&pieces_lock);
    return size;
}

/* Of *size, or half, and half again. Its memory is already counted. */
static void *largest_piece(Process *process, size_t *size)
{
    for (size_t half = *size; half >= PROGRAM_MEMORY_FIRST; half /= 2) {
        if (!process_count_memory(process, half))
            continue;
        void *start = mapping_memory(half);
        if (start) {
            *size = half;
            return start;
        }
        process_uncount_memory(process, half);
    }
    return NULL;
}

/* No lock while it is filled with zeros, which takes long: two threads may get the same size. */
Error process_memory_more(Process *process, void **address, size_t *size)
{
    MemoryPiece *piece = mem_alloc(sizeof *piece);

    if (!piece)
        return ERROR_NO_MEMORY;
    piece->size = next_size(process);
    piece->start = largest_piece(process, &piece->size);
    if (!piece->start) {
        mem_free(piece);
        return ERROR_NO_MEMORY;
    }
    memset(piece->start, 0, piece->size); /* it was another program's */
    Error e = code_add_memory(process->code, piece->start, piece->size, true);
    if (e != OK) {
        process_uncount_memory(process, piece->size);
        mem_free(piece->start);
        mem_free(piece);
        return e;
    }
    *address = piece->start;
    *size = piece->size;
    lock(&pieces_lock);
    piece->next = process->pieces.last;
    process->pieces.last = piece;
    unlock(&pieces_lock);
    return OK;
}

LookResult memory_more_look(const Process *process, size_t *pieces, size_t *bytes)
{
    LookWalk walk = { .left = LOOK_MOST };
    bool locked = look_lock(&pieces_lock);

    *pieces = *bytes = 0;
    for (const MemoryPiece *p = process->pieces.last; look_at(&walk, p, sizeof *p); p = p->next) {
        ++*pieces;
        *bytes += p->size;
    }
    look_unlock(&pieces_lock, locked);
    return walk.damaged ? LOOK_DAMAGED : LOOK_OK;
}

void process_memory_free(Process *process)
{
    lock(&pieces_lock); /* for memory_more_look */
    MemoryPiece *piece = process->pieces.last;
    process->pieces.last = NULL;
    unlock(&pieces_lock);
    while (piece) {
        MemoryPiece *next = piece->next;

        mem_free(piece->start);
        mem_free(piece);
        piece = next;
    }
}
