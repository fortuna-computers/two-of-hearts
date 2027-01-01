/* musl's src/stdio/funlockfile.c. Changed: no list of the thread's locks. */
#include "stdio_impl.h"

void funlockfile(FILE *f)
{
	if (f->lockcount == 1) {
		f->lockcount = 0;
		__unlockfile(f);
	} else {
		f->lockcount--;
	}
}
