/* musl's src/stdio/putc.h. Changed: the kernel's number of the thread, which a free lock doesn't need, and nobody to wake. */
#include "stdio_impl.h"
#include "atomic.h"
#include "calls.h"

__attribute__((__noinline__))
static int locking_putc(int c, FILE *f)
{
	if (a_cas(&f->lock, 0, FILE_BUSY)) __lockfile(f);
	c = putc_unlocked(c, f);
	a_store(&f->lock, 0);
	return c;
}

static inline int do_putc(int c, FILE *f)
{
	int l = f->lock;
	if (l && l == thread_number())
		return putc_unlocked(c, f);
	return locking_putc(c, f);
}
