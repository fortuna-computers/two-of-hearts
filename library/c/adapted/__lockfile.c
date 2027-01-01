/* musl's src/stdio/__lockfile.c. Changed: the kernel's number of the thread, and waiting as __lock does. */
#include "stdio_impl.h"
#include "atomic.h"
#include "calls.h"

int __lockfile(FILE *f)
{
	int self = thread_number();
	if (f->lock == self)
		return 0;
	while (a_cas(&f->lock, 0, self))
		sleep_ms(1);
	return 1;
}

void __unlockfile(FILE *f)
{
	a_store(&f->lock, 0);
}
