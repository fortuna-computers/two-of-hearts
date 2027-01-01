/* musl's src/exit/_Exit.c. Changed: our kernel's call. */
#include <stdlib.h>
#include "gate.h"

_Noreturn void _Exit(int ec)
{
	for (;;) kernel_call(CALL_EXIT, ec, 0, 0, 0, 0, 0);
}
