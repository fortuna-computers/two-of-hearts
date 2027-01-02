/* The numbers of open files, as POSIX has them, each for a stream of the kernel. FILE is built on them, and so is
 * the POSIX library. Full description: doc/internals/c-library.md
 *
 * After an error: -1, and errno; EBADF if the number isn't open. Any thread may use them. Not from a function of
 * b2h_signal_on, as malloc. */
#ifndef C_DESCRIPTORS_H
#define C_DESCRIPTORS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "error.h"
#include "program-types.h" /* Stream */
#include "wait.h"

#define DESCRIPTORS_MOST 1024

/* A path from the current folder, or a full one. flags: of <fcntl.h>. Returns the lowest free number. "/dev/tty" is the
 * terminal of TERMINAL, its `input` to read and its `output` to write; ENXIO: there is none. */
int descriptor_open(const char *path, int flags);

/* Waits for the first byte, and gives what there is. 0: the end. */
ssize_t descriptor_read(int number, void *to, size_t size);

/* Waits until all is in. Less than size: then the error comes with the next call. */
ssize_t descriptor_write(int number, const void *from, size_t size);

/* whence: SEEK_SET, SEEK_CUR or SEEK_END. Returns the new position. ESPIPE: not a file. */
off_t descriptor_move(int number, off_t distance, int whence);

/* The number is free also after an error, which is that of what was written before. Ends the calls of other threads. */
int descriptor_close(int number);

/* Something open gets the lowest free number from `lowest`, and is closed with it. flags: how it was opened, also
 * O_CLOEXEC. After an error it is still the caller's. */
int descriptor_add(Stream *stream, int flags, int lowest);

/* The same for a folder, which has no stream: only its full path, which is copied. Reading it is EISDIR. */
int descriptor_add_folder(const char *path, int flags);

/* `to`, which is closed if it was open, is from now on another number of what `from` is, with the same position and
 * flags, but for O_CLOEXEC. to under 0: the lowest free number from `lowest`. Returns the number. */
int descriptor_share(int from, int to, int lowest);

/* `to`, which needs not be open, is closed, and becomes what `from` is; `from` is free. Returns `to`. */
int descriptor_replace(int from, int to);

/* As it was opened, with those added later. */
int descriptor_flags(int number);

/* O_APPEND: from now on each write is at the end. O_CLOEXEC, of this number alone, is only kept. */
int descriptor_add_flags(int number, int flags);

/* From now on it has, of O_APPEND, O_NONBLOCK and O_CLOEXEC, exactly these. EINVAL: a file that was opened with
 * O_APPEND can't lose it. */
int descriptor_set_flags(int number, int flags);

/* NULL, and errno: not open, or a folder (EISDIR). Of /dev/tty, opened for both, the one to read. */
Stream *descriptor_stream(int number);

/* The same, but of /dev/tty, opened for both, the one to write. */
Stream *descriptor_stream_to_write(int number);

/* Its full path. false, and errno: not open, ENOTDIR: not a folder, ERANGE: it doesn't fit in size. */
bool descriptor_folder(int number, char *path, size_t size);

/* Something with an end and a position, unlike a pipe or a terminal. */
bool descriptor_is_file(int number);

/* What the hook terminal_of said of it, which is asked once. NULL, and errno: not open, or ENOTTY. */
void *descriptor_terminal(int number);

/* What the program was started with is in the table only when its number is needed: this puts all of it there. ENOMEM. */
int descriptors_ask_all(void);

/* The first open number from `from` on. -1: no more. What was handed over, and nothing has used yet, isn't among them. */
int descriptor_next(int from);

/* From here until descriptors_end_copy, all that this thread does with numbers is on a copy, and the other threads don't
 * see it: what a new program is to get. Waits while another thread has one. EINVAL: this thread has one already. */
int descriptors_begin_copy(void);
void descriptors_end_copy(void);

/* The first number from `from` on that a new program gets: open, a stream, and without O_CLOEXEC. Call
 * descriptors_ask_all first. -1: no more. A program gets one stream for each number, so of /dev/tty opened for both, 1 and
 * 2 are the one to write, and all others the one to read. */
int descriptor_next_given(int from, Stream **stream);

/* How to read from a terminal. */
typedef struct {
    uint32_t limit;        /* in ms; 0: don't wait, FOREVER */
    bool is_end_at_limit;  /* nothing came in time: 0 bytes, and no error */
    bool return_as_newline; /* each \r becomes \n */
} ReadRules;

/* For the POSIX library, before main. Each can be NULL. */
typedef struct {
    void (*no_reader)(void); /* before the EPIPE of a write that nobody will read */
    void (*begin)(void);     /* before a read, a write or a sleep, which may wait */
    bool (*again)(void);     /* an interruption ended a read or a write before it did anything: true repeats it */
    bool (*sleep_on)(void);  /* after each piece of a sleep, also if nothing interrupted it: true goes on with the rest */
    bool (*can_cancel)(void); /* whether the thread may be cancelled in this read or write: then it waits by the next one */
    /* Until the stream may have something, or room, or for no reason. ERROR_CANCELLED: the call ends. */
    Error (*wait)(Stream *stream, WaitFor wanted, uint32_t limit_ms);
    Error (*sleep)(uint32_t ms); /* in place of a sleep of res2h_wait. Doesn't return if the thread is cancelled */
    void *(*terminal_of)(Stream *stream); /* which terminal a stream is of, for the next one. NULL: none */
    void (*reading)(void *terminal, ReadRules *rules); /* before a read there. rules: as they are without a terminal */
} DescriptorHooks;

void descriptors_set_hooks(const DescriptorHooks *wanted);

#endif
