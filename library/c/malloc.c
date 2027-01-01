/* The names of malloc: musl has them in the file of its simple one. */
#include <stdlib.h>

void *__libc_malloc(size_t size)
{
    return __libc_malloc_impl(size);
}

void *malloc(size_t size)
{
    return __libc_malloc_impl(size);
}
