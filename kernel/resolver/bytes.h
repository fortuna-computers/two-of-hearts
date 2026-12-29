/* The bytes of what is open, a file or a block, at a position. Only for stream.c and block.c, which
 * check first that it was opened to write. A function that the module doesn't have is
 * ERROR_NOT_SUPPORTED, except flush. ERROR_GONE: its device went away. While a file is mapped they use
 * that memory, and what would change the size of anything mapped is ERROR_BLOCK_MAPPED. */
#ifndef BYTES_H
#define BYTES_H

#include "block.h" /* AT_END */
#include "resolver.h"

/* Fewer bytes than asked, or 0: the end. */
Error bytes_read(OpenResource *open, uint64_t position, void *to, size_t size, size_t *got);

/* These two take the turn to write, so that nobody else changes it in the middle; ERROR_STOPPED if
 * the program is being stopped while it waits for that.
 * *position can be AT_END, and becomes the place after what went in, also if only a part did. It
 * stays as it was if nothing was tried. */
Error bytes_write(OpenResource *open, uint64_t *position, const void *from, size_t size,
                  size_t *written);
Error bytes_resize(OpenResource *open, uint64_t size);

Error bytes_size(OpenResource *open, uint64_t *size);

/* may_write: whether who asks may, or else what others changed in a mapped file isn't saved. */
Error bytes_flush(OpenResource *open, bool may_write);

/* The memory of a file or block, for one more Block. *mapped is the Block's: false at first, and then
 * it has it already. */
Error bytes_map(OpenResource *open, bool may_write, bool *mapped, void **memory);

/* For a Block with *mapped, before resolver_close. The last one saves the file, and the error is that of
 * the save: the memory is gone in any case. Also in the thread of a program that is being stopped. */
Error bytes_unmap(OpenResource *open);

#endif
