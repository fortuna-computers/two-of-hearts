#include "links.h"

#define EXPORT __attribute__((visibility("default")))

EXPORT int links_entry;

EXPORT int links_next(void)
{
    return base_next();
}

EXPORT int library_entry(void *gate, const void *start)
{
    (void)gate, (void)start;
    links_entry = base_add_entry();
    return 0;
}
