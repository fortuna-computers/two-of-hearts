/* See LICENSE file for copyright and license details. */
#include <errno.h>
#include <unistd.h>

#include "util.h"

static int fflag = 0;

static void
usage(void)
{
	eprintf("usage: %s [-f] cmd [arg ...]\n", argv0);
}

int
main(int argc, char *argv[])
{
	int savederrno;

	ARGBEGIN {
	case 'f':
		fflag = 1;
		break;
	default:
		usage();
	} ARGEND

	if (!argc)
		usage();

	if (fflag || getpgrp() == getpid()) {
		/* Two of Hearts: vfork, since there is no fork. The child goes on below, and this one returns
		 * here when it has become cmd, or has ended. So the child must not call exit. */
		switch (vfork()) {
		case -1:
			eprintf("vfork:");
		case 0:
			break;
		default:
			return 0;
		}
	}
	if (setsid() < 0) {
		weprintf("setsid:");
		_exit(1);
	}
	execvp(argv[0], argv);
	savederrno = errno;
	weprintf("execvp %s:", argv[0]);

	_exit(126 + (savederrno == ENOENT));
}
