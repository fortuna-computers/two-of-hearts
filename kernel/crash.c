#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>

#include "kernel.h"
#include "log.h"
#include "platform.h"

/* May run in a signal handler or with any lock held, so: no locks, no mem_alloc. */
_Noreturn void kernel_crash(const char *format, ...)
{
    static atomic_flag taken = ATOMIC_FLAG_INIT;
    static _Thread_local bool crashing;

    if (crashing) /* a crash inside the crash */
        platform_halt();
    crashing = true;

    /* Another thread is already crashing, and is about to freeze this one. */
    if (atomic_flag_test_and_set(&taken))
        for (;;)
            time_now_us();
    threads_freeze();

    va_list args;
    va_start(args, format);
    log_crash(format, args);
    va_end(args);
    platform_halt();
}
