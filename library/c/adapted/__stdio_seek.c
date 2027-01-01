/* musl's src/stdio/__stdio_seek.c. Changed: a descriptor of ours. */
#include "stdio_impl.h"
#include "../descriptors.h"

off_t __stdio_seek(FILE *f, off_t off, int whence)
{
	return descriptor_move(f->fd, off, whence);
}
