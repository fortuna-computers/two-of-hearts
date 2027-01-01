/* base2h: starting other programs, and waiting for them. Full description: doc/developer/b2h-process.md
 *
 * Any thread may use these. In the function of b2h_signal_on, the two that wait only look, whatever their limit. */
#ifndef BASE2H_PROCESS_H
#define BASE2H_PROCESS_H

#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Stream, FOREVER */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef enum { B2H_FINISHED, B2H_CRASHED, B2H_STOPPED } B2hEndHow;

typedef struct {
    int number;
    B2hEndHow how;
    int result; /* only of B2H_FINISHED; else 0 */
} B2hEnd;

typedef enum { B2H_CHILD_ENDED, B2H_CHILD_PAUSED, B2H_CHILD_CONTINUED } B2hChangeType;

typedef struct {
    B2hChangeType type;
    B2hEnd end; /* number always; the rest if it ended */
} B2hChange;

/* What is written in one end is read in the other. Close yours once the programs have theirs, or the reader never gets
 * ERROR_STREAM_END. */
Error b2h_pipe_create(Stream **read_end, Stream **write_end);

/* path is full. args ends with NULL, and begins with the program's name; NULL is only that name. input, output, error
 * NULL: the caller's. It gets the variables and the current folder of now. number can be NULL. */
Error b2h_process_start(const char *path, const char **args, Stream *input, Stream *output, Stream *error,
                        int *number);

/* Until this child ends, or any with 0. Each end is given once; end can be NULL. ERROR_NOT_FOUND: no such child.
 * ERROR_INTERRUPTED: the function of b2h_signal_on ran, in the main thread. A "stop" meanwhile ends this program,
 * unless it reads its signals. */
Error b2h_process_wait(int number, B2hEnd *end, uint32_t limit_ms);

/* The same, and also until it is paused or continued. */
Error b2h_process_wait_change(int number, B2hChange *change, uint32_t limit_ms);

/* A program that this one started with the kernel's call is from now on a child for the two functions above. Call it
 * right after the start, once. ERROR_BAD_REQUEST: under 1, or it is a child already. ERROR_NO_MEMORY. */
Error b2h_process_add_child(int number);

Error b2h_process_stop(int number);     /* asks, as b2h_signal_send of "stop" */
Error b2h_process_end(int number);      /* by force; it may still be ending on return */
Error b2h_process_pause(int number);    /* OK also if it is paused already */
Error b2h_process_continue(int number); /* OK also if it isn't paused */

#pragma GCC visibility pop

#endif
