/* Reading and writing what is at a path as a stream, with time limits. For the kernel, which checks
 * what comes from programs. Full description: doc/internals/stream.md */
#ifndef STREAM_H
#define STREAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "resolver.h"
#include "resolver/resource.h" /* OPEN_READ and the others, SENDER_SIZE */

typedef struct Stream Stream;

/* limit_ms, in all of these: 0 tries once, FOREVER has no limit; else ERROR_TIME_LIMIT. Only 0 in
 * a thread that thread_create didn't make. A file is always ready, and so is the text of a database:
 * it ignores the limit, but a write to a file waits for the others that change the same file. ERROR_GONE: the device went away, or another thread
 * closed the stream. ERROR_STOPPED: the program of this thread is being stopped. ERROR_INTERRUPTED: its function
 * of process_on_signal must run; never with a limit of 0, nor for a file. */

/* how: as in resolver_open, with its errors. A file to write that is open as a database is written as a
 * database is; ERROR_BLOCK_MAPPED: OPEN_EMPTY, and it is mapped. A database is a file with its text, in TOML, as it is now;
 * what is written changes the database at the flush or the close. ERROR_WRONG_TYPE: a folder or a
 * block. The limit is for what takes long to open, such as a connection; what the module says if that fails
 * is an error too. After an error *stream is NULL. */
Error stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms);

/* Ends the calls that are in progress on it, and waits for them. No other may begin. It always closes: an
 * error says that the text of a database couldn't be saved. */
Error stream_close(Stream *stream);

/* The same, but the text of a database isn't saved. For a program that crashed. */
Error stream_abandon(Stream *stream);

/* Waits for the first byte, or a message, and gives what there is. got can be NULL.
 * ERROR_STREAM_END: each time; in a file, until it grows. ERROR_STREAM_LOST: once, and the next read goes on from the oldest
 * that is left. ERROR_STREAM_MESSAGE_TOO_LONG: *got is its length, and it stays.
 * ERROR_BAD_REQUEST: a pipe opened with OPEN_WRITE. */
Error stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms);

/* The same, with who sent the message, or "". ERROR_BAD_REQUEST: sender_size is less than
 * SENDER_SIZE. */
Error stream_read_from(Stream *stream, void *to, size_t size, size_t *got, char *sender,
                       size_t sender_size, uint32_t limit_ms);

/* Returns when all is in, and nobody else writes in the middle. After an error *written, which can
 * be NULL, says how much went in. ERROR_FILE_READ_ONLY: opened without OPEN_WRITE.
 * ERROR_STREAM_NO_READER: a pipe whose readers are gone. Interrupted when a part is in: OK with *written less than
 * size, or ERROR_INTERRUPTED if written is NULL. */
Error stream_write(Stream *stream, const void *from, size_t size, size_t *written,
                   uint32_t limit_ms);

/* The same, and says who sends it, for stream_read_from: only in messages of a stream in memory
 * (memory-stream.h), and else it is ignored. ERROR_BAD_REQUEST: SENDER_SIZE or more. */
Error stream_write_as(Stream *stream, const char *sender, const void *from, size_t size,
                      size_t *written, uint32_t limit_ms);

typedef enum { FROM_START, FROM_HERE, FROM_END } MoveFrom;

/* Where the next read or write of a file begins; *position, which can be NULL, says where that is.
 * Past the end is allowed: a write there fills the gap with zeros. ERROR_BAD_REQUEST: before 0 or
 * beyond 64 bits. ERROR_NOT_SUPPORTED: not a file. After an error it stays where it was. */
Error stream_move(Stream *stream, int64_t distance, MoveFrom from, uint64_t *position);

/* Returns when what was written would survive a power cut. OK if the module has nothing to do.
 * bad_line can be NULL: of the text of a database, the line that isn't valid, from 1, with
 * ERROR_BAD_TEXT; otherwise 0. */
Error stream_flush(Stream *stream, int *bad_line);

/* What it is, as in resource.h: of a file, also after it was removed or renamed. Of anything else only the type,
 * and the size if it has one; the text of a database is a RESOURCE_DATABASE with the size of the text. After an
 * error all is zeros. */
Error stream_info(Stream *stream, Details *details);

/* What tells it apart from all else that is open: two that opened the same thing get the same, while it is
 * open. For the locks of process. */
OpenResource *stream_resource(const Stream *stream);

typedef enum { WAIT_READ, WAIT_WRITE } WaitFor;
typedef struct {
    Stream *stream;
    WaitFor wanted;
    bool ready; /* filled in */
} StreamWait;

/* Until at least one is ready, and marks all that are; takes nothing from them. One whose call
 * would give an error is ready too. With count 0 it only sleeps. */
Error stream_wait(StreamWait *waits, int count, uint32_t limit_ms);

#endif
