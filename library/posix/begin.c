/* posix.1: what it does before main. */
#include "signals.h"

#include <signal.h>

/* If it returns, the write is EPIPE. */
static void no_reader(void)
{
    raise(SIGPIPE);
}

/* Called by library_entry (library/shared/gate.c). */
__attribute__((visibility("hidden"))) void library_begin(void)
{
    descriptors_set_hooks(&(DescriptorHooks){
        .no_reader = no_reader,
        .begin = signals_begin_wait,
        .again = signals_repeat_wait,
        .sleep_on = signals_repeat_sleep,
    });
}
