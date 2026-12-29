/* What comes from a program's memory and goes to it, in its calls. Another thread of the program may
 * change that memory meanwhile, so all is copied first, and checked after. */
#ifndef PROGRAM_MEMORY_H
#define PROGRAM_MEMORY_H

#include "process_internal.h"

/* False: a bad address, so the program is ending as crashed, and the call must return. */
bool copy_in(ProcessThread *thread, void *to, const void *from, size_t size);
bool copy_out(ProcessThread *thread, void *to, const void *from, size_t size);

/* A text of the program, in new memory. most: bytes, with the final zero. NULL: *error is
 * ERROR_BAD_REQUEST if it is longer, ERROR_NO_MEMORY, or ERROR_STOPPED if the program is ending as
 * crashed, and the call must return. */
char *copy_text_in(ProcessThread *thread, const char *text, size_t most, Error *error);

/* The same for a path. One that is too long is ERROR_FILE_BAD_NAME. */
char *copy_path_in(ProcessThread *thread, const char *path, Error *error);

#endif
