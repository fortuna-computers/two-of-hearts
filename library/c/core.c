/* core.1: what it does when a program starts. */
#include <stdlib.h>

#include "gate.h"
#include "stdio_impl.h"

/* Called by library_entry, before main (library/shared/gate.c). So it is the first function of atexit, which runs
 * after all those of the program. */
__attribute__((visibility("hidden"))) void library_begin(void)
{
    atexit(__stdio_exit);
}
