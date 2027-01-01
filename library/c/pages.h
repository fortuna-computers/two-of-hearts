/* Whole pages of memory, which malloc is built on. They come from memory_more, and the kernel never gets them back. */
#ifndef PAGES_H
#define PAGES_H

#include <stddef.h>

#define PAGE 4096

/* Zeros, at a multiple of PAGE. `size` is rounded up to pages. NULL: no memory. */
void *pages_take(size_t size);

/* What pages_take gave, whole, with the same size. */
void pages_give(void *pages, size_t size);

#endif
