/* A pty: what is between a terminal and the programs in it. Two streams and their settings, which do the echo,
 * the editing of a line, Ctrl-C and Ctrl-D. Only `ipc` makes them, when a program asks.
 * Full description: doc/internals/pty.md */
#ifndef PTY_H
#define PTY_H

#include <stdbool.h>

#include "error.h"
#include "resolver/resource.h"

#define PTY_SIDE_MAX 1000 /* the most columns, and rows */
#define PTY_QUEUE 4096    /* bytes, of each of the two streams */

typedef struct Pty Pty;

/* What is in the folder of a pty. */
typedef enum { PTY_INPUT, PTY_OUTPUT, PTY_SETTINGS, PTY_PIECES } PtyPiece;

/* All its memory is taken here. columns and rows: from 1 to PTY_SIDE_MAX. ERROR_NO_MEMORY: less than
 * MEMORY_KEPT_FREE would be left. After an error *pty is NULL. */
Error pty_create(int columns, int rows, Pty **pty);

Resource *pty_piece(Pty *pty, PtyPiece piece);

/* The module's `open` is about to give this piece. After it, `open` must succeed. */
void pty_use(Resource *piece);

/* Nobody finds it any more. Who has a piece open goes on, and the last one who closes one frees it all. gone:
 * its owner ended too, so the two streams are ERROR_GONE from now on, also for who waits. */
void pty_remove(Pty *pty, bool gone);

#endif
