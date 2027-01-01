/* The numbers of open files, as POSIX has them, each for a stream of the kernel. FILE is built on them, and so will be
 * the POSIX library. Full description: doc/internals/c-library.md
 *
 * After an error: -1, and errno; EBADF if the number isn't open. Any thread may use them. Not from a function of
 * b2h_signal_on, as malloc. */
#ifndef C_DESCRIPTORS_H
#define C_DESCRIPTORS_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#define DESCRIPTORS_MOST 1024

/* A path from the current folder, or a full one. flags: of <fcntl.h>. Returns the lowest free number. */
int descriptor_open(const char *path, int flags);

/* Waits for the first byte, and gives what there is. 0: the end. */
ssize_t descriptor_read(int number, void *to, size_t size);

/* Waits until all is in. Less than size: then the error comes with the next call. */
ssize_t descriptor_write(int number, const void *from, size_t size);

/* whence: SEEK_SET, SEEK_CUR or SEEK_END. Returns the new position. ESPIPE: not a file. */
off_t descriptor_move(int number, off_t distance, int whence);

/* The number is free also after an error, which is that of what was written before. Ends the calls of other threads. */
int descriptor_close(int number);

/* `to`, which needs not be open, is closed, and becomes what `from` is; `from` is free. Returns `to`. */
int descriptor_replace(int from, int to);

/* As it was opened, with those added later. */
int descriptor_flags(int number);

/* O_APPEND: from now on each write is at the end. O_CLOEXEC is only kept. */
int descriptor_add_flags(int number, int flags);

/* Something with an end and a position, unlike a pipe or a terminal. */
bool descriptor_is_file(int number);

#endif
