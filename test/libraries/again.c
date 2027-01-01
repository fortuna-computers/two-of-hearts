#include "links.h"

#include "process-start.h"

#define EXPORT __attribute__((visibility("default")))

EXPORT int again_entry, again_number;

EXPORT int again_next(void)
{
    return links_next();
}

EXPORT int library_entry(void *gate, const void *start)
{
    (void)gate;
    again_entry = base_add_entry();
    again_number = ((const ProcessStart *)start)->number;
    return 0;
}
