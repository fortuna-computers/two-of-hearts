/* base2h: the log, for the code of the library. */
#ifndef BASE2H_LOG_H
#define BASE2H_LOG_H

/* A line in /dev/log, which the first call opens. The texts are put one after the other, up to a NULL, and what is
 * too long is cut. What can't be written is given up. */
void log_line(const char *first, ...) __attribute__((sentinel));

#endif
