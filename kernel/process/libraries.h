/* Finds the libraries that a program needs, and those that they need, and reads them. */
#ifndef LIBRARIES_H
#define LIBRARIES_H

#include <stddef.h>

#include "platform.h"

/* For code_load: the program first, then its libraries, each after those that it needs. */
typedef struct {
    CodeFile files[CODE_FILES_MOST];
    size_t count;
    char *paths; /* of the libraries, in the same order, each with its zero, and "" after the last */
} Libraries;

/* name, file, size: the program's. parent: as in process_may_start, which is asked before each library.
 * CODE_NO_LIBRARY, and the log says what is missing and who needs it; CODE_NO_MEMORY; CODE_REFUSED. A program
 * that is damaged has no libraries, and code_load says what it is. Only after CODE_OK there is something to free,
 * and the program's file must stay until then. */
CodeStatus libraries_gather(const char *name, const void *file, size_t size, int parent, Libraries **libraries);

/* The files and the paths. Who wants to keep the paths sets `paths` to NULL. */
void libraries_free(Libraries *libraries);

/* The path with this index, or NULL: there are fewer. paths may be NULL: none. */
const char *libraries_path(const char *paths, size_t index);

#endif
