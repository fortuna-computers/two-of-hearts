/* musl's src/stdio/__stdio_exit.c. Changed: a lock that another thread has is tried for 100 ms only, and then what
 * it guards is left as it is. That thread may be waiting in a read, and the program would never end. */
#include "stdio_impl.h"
#include "fork_impl.h"
#include "atomic.h"
#include "calls.h"
#include "../../base2h/clock.h"

#define PATIENCE_US 100000

static int try_lock(volatile int *lock, int owner)
{
	int64_t start = 0, now = 0;

	while (a_cas(lock, 0, owner)) {
		if (b2h_clock_uptime(&now) != OK) return 0;
		if (!start) start = now;
		if (now - start > PATIENCE_US) return 0;
		sleep_ms(1);
	}
	return 1;
}

static void close_file(FILE *f)
{
	int self = thread_number();

	if (f->lock != self && !try_lock(&f->lock, self)) return;
	if (f->wpos != f->wbase) f->write(f, 0, 0);
	if (f->rpos != f->rend) f->seek(f, f->rpos-f->rend, SEEK_CUR);
}

void __stdio_exit(void)
{
	FILE *f;
	if (try_lock(__stdio_ofl_lockptr, 1))
		for (f=*__ofl_head(); f; f=f->next) close_file(f);
	close_file(__stdin_used);
	close_file(__stdout_used);
	close_file(__stderr_used);
}

weak_alias(__stdio_exit, __stdio_exit_needed);
