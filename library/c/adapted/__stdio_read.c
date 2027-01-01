/* musl's src/stdio/__stdio_read.c. Changed: two reads of a descriptor of ours in place of readv. */
#include "stdio_impl.h"
#include "../descriptors.h"

size_t __stdio_read(FILE *f, unsigned char *buf, size_t len)
{
	size_t direct = len - !!f->buf_size;
	ssize_t cnt;

	/* All but the last byte goes to its place, and that one comes with what fills the buffer. */
	if (direct) {
		cnt = descriptor_read(f->fd, buf, direct);
		if (cnt <= 0) goto end;
		if (cnt < direct || !f->buf_size) return cnt;
	}
	cnt = descriptor_read(f->fd, f->buf, f->buf_size);
	if (cnt <= 0) {
		if (direct) return direct; /* the next read says it again */
		goto end;
	}
	f->rpos = f->buf;
	f->rend = f->buf + cnt;
	buf[len-1] = *f->rpos++;
	return len;
end:
	f->flags |= cnt ? F_ERR : F_EOF;
	return 0;
}
