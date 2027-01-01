/* musl's src/stdio/ftrylockfile.c. Changed: the kernel's number of the thread, and no list of its locks. */
#include "stdio_impl.h"
#include "atomic.h"
#include "calls.h"
#include <limits.h>

int ftrylockfile(FILE *f)
{
	int self = thread_number();
	if (f->lock == self) {
		if (f->lockcount == LONG_MAX)
			return -1;
		f->lockcount++;
		return 0;
	}
	if (a_cas(&f->lock, 0, self))
		return -1;
	f->lockcount = 1;
	return 0;
}
