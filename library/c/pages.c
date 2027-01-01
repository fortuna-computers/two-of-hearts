/* The free pages are in a list, by address, which is inside them. */
#include "pages.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "calls.h"
#include "lock.h"

typedef struct Stretch Stretch;
struct Stretch {
    Stretch *next;
    size_t size;
    bool zeros; /* all but this header */
};

static Stretch *first;
static volatile int list_lock[1];

static size_t whole_pages(size_t size)
{
    return (size + PAGE - 1) & -(size_t)PAGE;
}

static bool touch(const Stretch *stretch, const Stretch *next)
{
    return next && (const char *)stretch + stretch->size == (const char *)next;
}

static void join_next(Stretch *stretch)
{
    Stretch *next = stretch->next;

    stretch->next = next->next;
    stretch->size += next->size;
    stretch->zeros = stretch->zeros && next->zeros;
    memset(next, 0, sizeof *next);
}

static void add(void *pages, size_t size, bool zeros)
{
    Stretch *stretch = pages, *before = NULL;

    for (Stretch *s = first; s && s < stretch; s = s->next)
        before = s;
    *stretch = (Stretch){ .next = before ? before->next : first, .size = size, .zeros = zeros };
    if (before)
        before->next = stretch;
    else
        first = stretch;
    if (touch(stretch, stretch->next))
        join_next(stretch);
    if (before && touch(before, stretch))
        join_next(before);
}

/* From the end of the smallest stretch where they fit, so that the large ones stay whole. NULL: there is none. */
static void *take(size_t size, bool *zeros)
{
    Stretch **best = NULL;

    for (Stretch **link = &first; *link; link = &(*link)->next)
        if ((*link)->size >= size && (!best || (*link)->size < (*best)->size))
            best = link;
    if (!best)
        return NULL;

    Stretch *stretch = *best;
    *zeros = stretch->zeros;
    stretch->size -= size;
    if (stretch->size)
        return (char *)stretch + stretch->size;
    *best = stretch->next;
    memset(stretch, 0, sizeof *stretch);
    return stretch;
}

/* One more piece from the kernel, whose address is only a multiple of 16. false: it has no more. */
static bool add_piece(void)
{
    void *address;
    size_t size;

    if (memory_more(&address, &size) != OK)
        return false;

    uintptr_t start = whole_pages((uintptr_t)address), end = ((uintptr_t)address + size) & -(uintptr_t)PAGE;
    if (start < end)
        add((void *)start, end - start, true);
    return true;
}

void *pages_take(size_t size)
{
    bool zeros = false;
    void *pages;

    if (size == 0 || size > SIZE_MAX - PAGE)
        return NULL;
    size = whole_pages(size);
    LOCK(list_lock);
    while (!(pages = take(size, &zeros)) && add_piece())
        ;
    UNLOCK(list_lock);
    if (pages && !zeros)
        memset(pages, 0, size);
    return pages;
}

void pages_give(void *pages, size_t size)
{
    LOCK(list_lock);
    add(pages, whole_pages(size), false);
    UNLOCK(list_lock);
}
