/* musl's src/malloc/mallocng/glue.h. Changed: pages come from library/c/pages.h, in place of mmap, and never grow with
 * mremap; the secret is from /dev/random; the lock is always used, since nobody tells the library that a program
 * starts a thread; nothing is there for fork; and assert is never left out. */
#ifndef MALLOC_GLUE_H
#define MALLOC_GLUE_H

#include <stdint.h>
#include <sys/mman.h>
#include <string.h>
#include <errno.h>
#include "atomic.h"
#include "lock.h"
#include "dynlink.h"
#include "calls.h"
#include "../pages.h"

// use macros to appropriately namespace these.
#define size_classes __malloc_size_classes
#define ctx __malloc_context
#define alloc_meta __malloc_alloc_meta
#define is_allzero __malloc_allzerop
#define dump_heap __dump_heap

#define malloc __libc_malloc_impl
#define realloc __libc_realloc
#define free __libc_free

#define USE_MADV_FREE 0

#if USE_REAL_ASSERT
#include <assert.h>
#else
#undef assert
// the asm: on riscv, gcc sees a_crash as a trap, without any other effect, and leaves out the whole call of a function
// that only checks, such as free's of get_nominal_size.
#define assert(x) do { if (!(x)) { __asm__ __volatile__ ("" : : : "memory"); a_crash(); } } while(0)
#endif

static inline void *map_pages(size_t size)
{
	void *pages = pages_take(size);
	if (pages) return pages;
	errno = ENOMEM;
	return MAP_FAILED;
}

#define mmap(start, size, protection, flags, file, position) map_pages(size)
#define munmap pages_give
#define madvise(start, size, advice) 0
#define mremap(start, old_size, new_size, flags) MAP_FAILED

#define DISABLE_ALIGNED_ALLOC (__malloc_replaced && !__aligned_alloc_replaced)

static inline uint64_t get_random_secret()
{
	uint64_t secret = (uintptr_t)&secret * 1103515245, random;
	size_t got = 0;
	Stream *stream;
	if (kernel_stream_open("/dev/random", OPEN_READ, &stream, 0) != OK) return secret;
	if (kernel_stream_read(stream, &random, sizeof random, &got, 0) == OK && got == sizeof random)
		secret = random;
	kernel_stream_close(stream);
	return secret;
}

#define PAGESIZE PAGE

#define MT 1

#define RDLOCK_IS_EXCLUSIVE 1

__attribute__((__visibility__("hidden")))
extern int __malloc_lock[1];

#define LOCK_OBJ_DEF \
int __malloc_lock[1]

static inline void rdlock()
{
	if (MT) LOCK(__malloc_lock);
}
static inline void wrlock()
{
	if (MT) LOCK(__malloc_lock);
}
static inline void unlock()
{
	UNLOCK(__malloc_lock);
}
static inline void upgradelock()
{
}

#endif
