/* base2h: the log. Full description: doc/developer/b2h-log.md */
#ifndef BASE2H_LOG_H
#define BASE2H_LOG_H

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* Writes the text, of one or more lines, with no newline needed, in the log, which puts the program's name on each
 * line. ERROR_TIME_LIMIT: others kept the log busy for 1 s. An empty text does nothing. */
Error b2h_log(const char *text);

#pragma GCC visibility pop

/* For the code of the library, and not exported: one line, of the texts put one after the other, up to a NULL. What
 * is too long is cut. What can't be written is given up. */
void log_line(const char *first, ...) __attribute__((sentinel));

#endif
