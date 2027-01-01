/* musl's src/stdio/__stdio_close.c. Changed: a descriptor of ours. */
#include "stdio_impl.h"
#include "../descriptors.h"

int __stdio_close(FILE *f)
{
	return descriptor_close(f->fd);
}
