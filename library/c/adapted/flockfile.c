/* musl's src/stdio/flockfile.c. Changed: no list of the thread's locks. */
#include "stdio_impl.h"

void flockfile(FILE *f)
{
	if (!ftrylockfile(f)) return;
	__lockfile(f);
	f->lockcount = 1;
}
