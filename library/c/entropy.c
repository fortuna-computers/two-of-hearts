/* Random bytes, from /dev/random. */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <sys/random.h>
#include <unistd.h>

#include "../base2h/random.h"
#include "errors.h"

/* It never waits, so the flags change nothing. */
ssize_t getrandom(void *to, size_t size, unsigned flags)
{
    if (flags & ~(GRND_NONBLOCK | GRND_RANDOM | GRND_INSECURE)) {
        errno = EINVAL;
        return -1;
    }
    if (size > SSIZE_MAX)
        size = SSIZE_MAX;

    Error e = b2h_random(to, size);

    if (e == OK)
        return (ssize_t)size;
    errno = error_to_errno(e);
    return -1;
}

int getentropy(void *to, size_t size)
{
    if (size > 256) { /* as POSIX says */
        errno = EIO;
        return -1;
    }
    return getrandom(to, size, 0) < 0 ? -1 : 0;
}
