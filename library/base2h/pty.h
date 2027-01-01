/* base2h: the pty, what is between a terminal and the programs in it. Full description: doc/developer/b2h-pty.md
 * What is in its folder, `input`, `output` and `settings`, is opened with res2h. Any thread may use these. */
#ifndef BASE2H_PTY_H
#define BASE2H_PTY_H

#include <stddef.h>

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* Creates pty1, or the next free number, in this program's own `shared`; path gets its folder. columns and rows: 1 to
 * 1,000. ERROR_BAD_REQUEST: those, or the path doesn't fit in size; then nothing is created. */
Error b2h_pty_create(int columns, int rows, char *path, size_t size);

/* The folder of the terminal where this program runs, from the variable TERMINAL. NULL: none. The text is good until
 * the variable is changed. It doesn't look whether the folder is there. */
const char *b2h_pty_own(void);

#pragma GCC visibility pop

#endif
