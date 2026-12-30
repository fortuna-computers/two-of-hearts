#include "resolver/open-wait.h"

#include "resolver/waits.h"

static Error ask(OpenResource *open)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    e = resource->opened(resource);
    resolver_end(open);
    return e;
}

Error open_wait(OpenResource *open, uint32_t limit_ms)
{
    Resource *resource;
    Waiter waiter;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    WaitItem item = { .resource = resource };
    bool at_once = !resource->opened;
    resolver_end(open);
    if (at_once)
        return OK;
    waits_begin(&waiter, &item, 1, limit_ms);
    do
        e = ask(open);
    while (e == ERROR_NOTHING_NOW && (e = waits_sleep(&waiter)) == OK);
    waits_end(&waiter);
    return e;
}
