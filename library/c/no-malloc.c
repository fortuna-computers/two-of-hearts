/* What atexit asks for beyond its first 32 functions. There is no malloc until 8.2.2, so it refuses them. */
#include <stdlib.h>

void *__libc_calloc(size_t count, size_t size)
{
    (void)count, (void)size;
    return NULL;
}
