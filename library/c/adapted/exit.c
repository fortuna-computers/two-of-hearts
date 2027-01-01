/* musl's src/exit/exit.c. Changed: no lists of destructors, which the kernel's loader doesn't know, and no
 * __stdio_exit: core.1 will register it with atexit. */
#include <stdlib.h>
#include "libc.h"

_Noreturn void exit(int code)
{
	__funcs_on_exit();
	_Exit(code);
}
