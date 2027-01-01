/* musl's src/stdio/freopen.c. Changed: descriptors of ours; without a name, only a way of opening that the number
 * already allows, which then counts; and when it is written is that of the new file. */
#include "stdio_impl.h"
#include <fcntl.h>
#include "../descriptors.h"

/* The basic idea of this implementation is to open a new FILE,
 * hack the necessary parts of the new FILE into the old one, then
 * close the new FILE. */

/* Locking IS necessary because another thread may provably hold the
 * lock, via flockfile or otherwise, when freopen is called, and in that
 * case, freopen cannot act until the lock is released. */

static const unsigned way_flags = F_NORD | F_NOWR | F_APP;

/* The same file, in another way. */
static int change_way(FILE *f, int fl)
{
	int now = descriptor_flags(f->fd), way = fl & O_ACCMODE;

	if (now < 0) return -1;
	if ((now & O_ACCMODE) != O_RDWR && (now & O_ACCMODE) != way) {
		errno = EBADF;
		return -1;
	}
	if (descriptor_add_flags(f->fd, fl & (O_APPEND|O_CLOEXEC)) < 0) return -1;
	f->flags = f->flags & ~way_flags | (way == O_RDONLY ? F_NOWR : way == O_WRONLY ? F_NORD : 0) |
		(fl & O_APPEND ? F_APP : 0);
	return 0;
}

FILE *freopen(const char *restrict filename, const char *restrict mode, FILE *restrict f)
{
	int fl = __fmodeflags(mode);
	FILE *f2;

	FLOCK(f);

	fflush(f);

	if (!filename) {
		if (change_way(f, fl) < 0) goto fail;
	} else {
		f2 = fopen(filename, mode);
		if (!f2) goto fail;
		if (descriptor_replace(f2->fd, f->fd) < 0) goto fail2;
		f2->fd = -1; /* avoid closing in fclose */

		if (!(f->flags & F_SVB)) f->lbf = f2->lbf;
		f->flags = (f->flags & (F_PERM | F_SVB)) | f2->flags;
		f->read = f2->read;
		f->write = f2->write;
		f->seek = f2->seek;
		f->close = f2->close;

		fclose(f2);
	}

	f->mode = 0;
	f->locale = 0;
	FUNLOCK(f);
	return f;

fail2:
	fclose(f2);
fail:
	if (f->flags & F_PERM) {
		fclose(f);
		FUNLOCK(f); /* it is still there, for other threads */
	} else {
		fclose(f);
	}
	return NULL;
}
