/* posix.1: what it does before main. */
#include "signals.h"
#include "sockets.h"
#include "terminal.h"
#include "threads.h"

#include <signal.h>
#include <string.h>

#include "gate.h"

/* The name before what warn and err write (musl's src/legacy/err.c). */
extern char *__progname;
char *__progname = "";

/* If it returns, the write is EPIPE. */
static void no_reader(void)
{
    raise(SIGPIPE);
}

static void find_name(void)
{
    const ProcessStart *own = process_own();

    if (own->arg_count < 1)
        return;

    char *slash = strrchr(own->args[0], '/');

    __progname = slash ? slash + 1 : own->args[0];
}

/* Called by library_entry (library/shared/gate.c). */
__attribute__((visibility("hidden"))) void library_begin(void)
{
    find_name();
    threads_begin();
    descriptors_set_hooks(&(DescriptorHooks){
        .no_reader = no_reader,
        .begin = signals_begin_wait,
        .again = signals_repeat_wait,
        .sleep_on = signals_repeat_sleep,
        .can_cancel = cancel_at_point,
        .wait = cancel_wait,
        .sleep = cancel_sleep,
        .terminal_of = terminal_of,
        .reading = terminal_reading,
        .record_of = socket_of_stream,
        .opened = special_opened,
    });
    inherit_take();
}
