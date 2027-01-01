#include "links.h"

#define EXPORT __attribute__((visibility("default")))

static int count, entries;

EXPORT int base_next(void)
{
    return ++count;
}

EXPORT int base_add_entry(void)
{
    return ++entries;
}

EXPORT int library_entry(void *gate, const void *start)
{
    (void)gate, (void)start;
    base_add_entry();
    return 0;
}
