/* musl's src/stdio/__stdio_write.c. Changed: writes of a descriptor of ours in place of writev. What is new joins what
 * waits in the buffer, if it fits, so that a line that ends with putc is one write. */
#include <string.h>
#include "stdio_impl.h"
#include "../descriptors.h"

/* How much is left to write, after an error. */
static size_t write_all(FILE *f, const unsigned char *from, size_t len)
{
	while (len) {
		ssize_t cnt = descriptor_write(f->fd, from, len);
		if (cnt < 0) break;
		from += cnt;
		len -= cnt;
	}
	return len;
}

size_t __stdio_write(FILE *f, const unsigned char *buf, size_t len)
{
	size_t waiting = f->wpos - f->wbase, direct = len, left;

	if (waiting && len <= f->wend - f->wpos) {
		memcpy(f->wpos, buf, len);
		waiting += len;
		direct = 0;
	}
	left = write_all(f, f->wbase, waiting);
	left = left ? left + direct : write_all(f, buf, direct);
	if (left) {
		f->wpos = f->wbase = f->wend = 0;
		f->flags |= F_ERR;
		return left < len ? len - left : 0;
	}
	f->wend = f->buf + f->buf_size;
	f->wpos = f->wbase = f->buf;
	return len;
}
