/* What a program finds in its memory when it starts. Programs include it too.
 * Full description: doc/internals/process.md */
#ifndef PROCESS_START_H
#define PROCESS_START_H

/* It, the lists and the texts are in the program's own stack, and it may change them. */
typedef struct {
    int number; /* the program's own */
    int arg_count;
    char **args; /* the first is the program's name, as in C; NULL after the last */
    char **env;  /* "NAME=value"; NULL after the last */
    const char *folder;
} ProcessStart;

#endif
