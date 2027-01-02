/* abort, as a crash, so that the log says where. What the buffers of stdio.h have is lost. It is no SIGABRT: a
 * function for that runs only with raise (doc/internals/posix.md). */
#include <stdlib.h>

_Noreturn void abort(void)
{
    for (;;)
        *(volatile char *)0 = 0; /* as a_crash of musl, but the log then says "in abort" */
}
