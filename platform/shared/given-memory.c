#include "given-memory.h"

#include "kernel.h"
#include "platform.h"

static GivenPiece *find(GivenList *list, uintptr_t start)
{
    GivenPiece *piece = atomic_load(&list->first);

    while (piece && !(piece->times > 0 && atomic_load(&piece->start) == start))
        piece = piece->next;
    return piece;
}

/* A free one, or a new one. Pieces stay in the list until the end, so that given_owns never finds one
 * that was freed. NULL: no memory, or no place. */
static GivenPiece *find_free(GivenList *list, int most)
{
    GivenPiece *first = atomic_load(&list->first), *piece = first;

    while (piece && piece->times > 0)
        piece = piece->next;
    if (piece)
        return piece;
    int index = first ? first->index + 1 : 0;
    if (index >= most || !(piece = mem_alloc(sizeof *piece)))
        return NULL;
    *piece = (GivenPiece){ .index = index, .next = first };
    atomic_store(&list->first, piece);
    return piece;
}

Error given_add(GivenList *list, const void *start, size_t size, bool write, int most,
                GivenPiece **out)
{
    uintptr_t from = (uintptr_t)start;
    GivenPiece *piece = find(list, from);

    if (piece) {
        if (atomic_load(&piece->end) != from + size)
            kernel_crash("code_add_memory: the memory at %p with another size, %zu", start, size);
        if (write)
            atomic_store(&piece->write, true);
    } else {
        piece = find_free(list, most);
        if (!piece)
            return ERROR_NO_MEMORY;
        atomic_store(&piece->write, write);
        atomic_store(&piece->start, from);
        atomic_store(&piece->end, from + size); /* last: until then it owns nothing */
    }
    piece->times++;
    *out = piece;
    return OK;
}

int given_remove(GivenList *list, const void *start)
{
    GivenPiece *piece = find(list, (uintptr_t)start);

    if (!piece)
        kernel_crash("code_remove_memory: %p wasn't given", start);
    if (--piece->times > 0)
        return -1;
    atomic_store(&piece->end, 0); /* first, as above */
    atomic_store(&piece->start, 0);
    return piece->index;
}

bool given_owns(GivenList *list, uintptr_t p, size_t size, bool write)
{
    for (GivenPiece *piece = atomic_load(&list->first); piece; piece = piece->next) {
        uintptr_t end = atomic_load(&piece->end), start = atomic_load(&piece->start);

        if (p >= start && p < end && size <= end - p && (!write || atomic_load(&piece->write)))
            return true;
    }
    return false;
}

void given_free(GivenList *list)
{
    GivenPiece *piece = atomic_load(&list->first);

    while (piece) {
        GivenPiece *next = piece->next;

        mem_free(piece);
        piece = next;
    }
    atomic_store(&list->first, NULL);
}
