/* What a program is started with, and what it finds in its memory then. Programs include it too.
 * Full description: doc/internals/process.md */
#ifndef PROCESS_START_H
#define PROCESS_START_H

#include <stdbool.h>

/* Something that a program has open, of any type. */
typedef struct Handle Handle;

#define INHERITED_LABEL_SIZE 32 /* with the final zero */
#define INHERITED_MOST 1000     /* resources of one program */

typedef struct {
    const char *label; /* such as "output": 1 to 31 bytes of UTF-8, not repeated */
    Handle *open;      /* that the parent has open: a stream, block or database */
} InheritedResource;

typedef struct {
    const char *path;  /* the program's file */
    const char **args; /* ends with NULL; the first is the program's name, as in C */
    const char **env;  /* "NAME=value"; ends with NULL. NULL: none */
    const char *folder; /* NULL: "/" */
    const InheritedResource *resources; /* shared with the parent; each closes its own */
    int resource_count;
    bool ends_with_parent; /* it gets "stop" when its parent ends, and is ended by force 2 seconds later */
} ProcessDescription;

/* It, the lists and the texts are in the program's own stack, and it may change them. */
typedef struct {
    int number; /* the program's own */
    int arg_count;
    char **args; /* the first is the program's name, as in C; NULL after the last */
    char **env;  /* "NAME=value"; NULL after the last */
    const char *folder;
} ProcessStart;

#endif
