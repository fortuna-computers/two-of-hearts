/* Reading and writing any part of what is at a path: a file, or a block of a module. For the
 * kernel, which checks what comes from programs. Full description: doc/internals/block.md */
#ifndef BLOCK_H
#define BLOCK_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "resolver/resource.h" /* OPEN_READ and the others */

typedef struct Block Block;

#define AT_END UINT64_MAX /* a position for block_write */

/* All of these: ERROR_GONE if the device went away; ERROR_NOT_SUPPORTED if the module can't do it.
 * Writing and resizing wait for others that change the same file, so only in a thread of
 * thread_create if there may be any; ERROR_STOPPED: the program of this thread is being stopped
 * meanwhile. Without OPEN_WRITE they are ERROR_FILE_READ_ONLY. */

/* how: as in resolver_open, with its errors. ERROR_BAD_REQUEST: with OPEN_END; use AT_END.
 * ERROR_WRONG_TYPE: it is neither. After an error *block is NULL. */
Error block_open(const char *path, unsigned how, Block **block);

/* Waits for the calls that are in progress on it. No other may begin. */
Error block_close(Block *block);

/* Fewer bytes than asked, or 0: the end. got can be NULL. */
Error block_read(Block *block, uint64_t position, void *to, size_t size, size_t *got);

/* All of it, and nobody else changes the file in the middle. Past the end, the gap is filled with
 * zeros. AT_END finds the end and writes there in one step. After an error *written, which can be
 * NULL, says how much went in. */
Error block_write(Block *block, uint64_t position, const void *from, size_t size, size_t *written);

Error block_size(Block *block, uint64_t *size);

/* What is new is zeros. */
Error block_resize(Block *block, uint64_t size);

/* Returns when what was written would survive a power cut. */
Error block_flush(Block *block);

#endif
