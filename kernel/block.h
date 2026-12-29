/* Reading and writing any part of what is at a path: a file, or a block of a module. For the
 * kernel, and for programs, whose Block * is only a number (process/calls-blocks.c). A database is a block with its text, as in stream.h.
 * Full description: doc/internals/block.md */
#ifndef BLOCK_H
#define BLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "resolver/resource.h" /* OPEN_READ and the others */
#include "stream.h"

typedef struct Block Block;

#define AT_END UINT64_MAX /* a position for block_write */

/* All of these: ERROR_GONE if the device went away; ERROR_NOT_SUPPORTED if the module can't do it.
 * Writing and resizing wait for others that change the same file, so only in a thread of
 * thread_create if there may be any; ERROR_STOPPED: the program of this thread is being stopped
 * meanwhile. Without OPEN_WRITE they are ERROR_FILE_READ_ONLY. */

/* how: as in resolver_open, with its errors. ERROR_BAD_REQUEST: with OPEN_END; use AT_END.
 * ERROR_WRONG_TYPE: a folder or a stream. OPEN_EMPTY waits as a write does; ERROR_BLOCK_MAPPED: the file
 * is mapped. After an error *block is NULL. */
Error block_open(const char *path, unsigned how, Block **block);

/* A block of the file that a stream has open, which may write if the stream may. It is independent: the stream may
 * close first, and its position stays. ERROR_WRONG_TYPE: not a file. ERROR_FILE_OPEN: the file was open as a
 * database when the stream was opened to write, so the stream has a text of its own. After an error *block is
 * NULL. */
Error block_from_stream(Stream *stream, Block **block);

/* Waits for the calls that are in progress on it. No other may begin, and the memory of block_map is
 * gone. It always closes: an error says that a mapped file, or the text of a database, couldn't be saved. */
Error block_close(Block *block);

/* The same, but the text of a database isn't saved. For a program that crashed. */
Error block_abandon(Block *block);

/* Fewer bytes than asked, or 0: the end. got can be NULL. */
Error block_read(Block *block, uint64_t position, void *to, size_t size, size_t *got);

/* All of it, and nobody else changes the file in the middle. Past the end, the gap is filled with
 * zeros. AT_END finds the end and writes there in one step. After an error *written, which can be
 * NULL, says how much went in. */
Error block_write(Block *block, uint64_t position, const void *from, size_t size, size_t *written);

Error block_size(Block *block, uint64_t *size);

/* As stream_info. */
Error block_info(Block *block, Details *details);

/* As stream_resource. */
OpenResource *block_resource(const Block *block);

/* Was it opened with OPEN_WRITE? For the calls of programs. */
bool block_may_write(const Block *block);

/* What is new is zeros. ERROR_BLOCK_MAPPED here, or from a write past the end: somebody has it
 * mapped, so its size can't change. */
Error block_resize(Block *block, uint64_t size);

/* Returns when what was written would survive a power cut. bad_line can be NULL: of the text of a
 * database, the line that isn't valid, from 1, with ERROR_BAD_TEXT; otherwise 0. */
Error block_flush(Block *block, int *bad_line);

/* All the contents in memory, until block_close: the same memory for all who map it, and for the
 * calls, also those of streams. A file is saved by a flush of anyone who may write, and when the last
 * one that mapped it closes. ERROR_FILE_OPEN: the file is open as a database. ERROR_NO_MEMORY: it is too
 * big, or a program has no area left (memory protection). After an error *memory is NULL. It waits as a
 * write does. In a program the memory is only for reading without OPEN_WRITE. */
Error block_map(Block *block, void **memory);

#endif
