/* musl's src/stdio/tmpfile.c. Changed: a descriptor of ours, and only a name that is taken is tried again. */
#include <stdio.h>
#include <fcntl.h>
#include <stdlib.h>
#include "stdio_impl.h"
#include "../descriptors.h"

#define MAXTRIES 100

FILE *tmpfile(void)
{
	char s[] = "/tmp/tmpfile_XXXXXX";
	int fd;
	FILE *f;
	int try;
	for (try=0; try<MAXTRIES; try++) {
		__randname(s+13);
		fd = descriptor_open(s, O_RDWR|O_CREAT|O_EXCL);
		if (fd >= 0) {
			remove(s);
			f = __fdopen(fd, "w+");
			if (!f) {
				descriptor_close(fd);
				errno = ENOMEM;
			}
			return f;
		}
		if (errno != EEXIST) return 0;
	}
	return 0;
}
