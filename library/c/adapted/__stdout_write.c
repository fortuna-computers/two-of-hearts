/* musl's src/stdio/__stdout_write.c. Changed: a file waits for a full buffer, and not all but a terminal. */
#include "stdio_impl.h"
#include "../descriptors.h"

size_t __stdout_write(FILE *f, const unsigned char *buf, size_t len)
{
	f->write = __stdio_write;
	if (!(f->flags & F_SVB) && descriptor_is_file(f->fd))
		f->lbf = -1;
	return __stdio_write(f, buf, len);
}
