/* musl's src/stdio/fopen.c. Changed: a descriptor of ours. */
#include "stdio_impl.h"
#include <fcntl.h>
#include <string.h>
#include <errno.h>
#include "../descriptors.h"

FILE *fopen(const char *restrict filename, const char *restrict mode)
{
	FILE *f;
	int fd;

	/* Check for valid initial mode character */
	if (!strchr("rwa", *mode)) {
		errno = EINVAL;
		return 0;
	}

	fd = descriptor_open(filename, __fmodeflags(mode));
	if (fd < 0) return 0;

	f = __fdopen(fd, mode);
	if (f) return f;

	descriptor_close(fd);
	errno = ENOMEM;
	return 0;
}
