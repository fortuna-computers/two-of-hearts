/* musl's src/stdio/getc.h. Changed: the kernel's number of the thread, which a free lock doesn't need, and nobody to wake. */
#include "stdio_impl.h"
#include "atomic.h"
#include "calls.h"

__attribute__((__noinline__))
static int locking_getc(FILE *f)
{
	if (a_cas(&f->lock, 0, FILE_BUSY)) __lockfile(f);
	int c = getc_unlocked(f);
	a_store(&f->lock, 0);
	return c;
}

static inline int do_getc(FILE *f)
{
	int l = f->lock;
	if (l && l == thread_number())
		return getc_unlocked(f);
	return locking_getc(f);
}
