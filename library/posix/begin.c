/* posix.1: what it does before main. */
#include "posix.h"

#include <stdio.h>
#include <stdlib.h>

#include "gate.h"

/* As a "stop" does to a program that reads no signals, so its parent hears `stopped`. It will be SIGPIPE (8.3.1.4). */
static void end_itself(void)
{
    char path[32];

    snprintf(path, sizeof path, "/proc/%d", process_own()->number);
    res2h_remove(path);
    _Exit(1); /* not without memory for that */
}

/* Called by library_entry (library/shared/gate.c). */
__attribute__((visibility("hidden"))) void library_begin(void)
{
    descriptors_set_hooks(&(DescriptorHooks){ .no_reader = end_itself });
}
