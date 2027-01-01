/* musl's src/stdio/ofl.c. Changed: __ofl_head, for __stdio_exit, which doesn't wait for the lock without a limit. */
#include "stdio_impl.h"
#include "lock.h"
#include "fork_impl.h"

static FILE *ofl_head;
static volatile int ofl_lock[1];
volatile int *const __stdio_ofl_lockptr = ofl_lock;

FILE **__ofl_lock()
{
	LOCK(ofl_lock);
	return &ofl_head;
}

void __ofl_unlock()
{
	UNLOCK(ofl_lock);
}

FILE **__ofl_head()
{
	return &ofl_head;
}
