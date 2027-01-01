/* What the try-out programs of the libraries write with, in place of printf. */
#ifndef SAY_H
#define SAY_H

/* To the program's `output`, with res2h_stream_write. Only %d (int), %s and %%; any other % is written as it is.
 * Without an `output` it writes nothing. */
void say(const char *format, ...);

#endif
