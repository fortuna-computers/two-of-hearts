/* What the files that read a line at the prompt share: typing.c, complete.c and view.c, with kshell's line.c. */
#ifndef SHELL_TYPING_H
#define SHELL_TYPING_H

#include "kshell/line.h"
#include "shell.h"

/* ---- complete.c ---- */

typedef enum {
    TAB_NOTHING,
    TAB_CHANGED,
    TAB_SEVERAL, /* nothing could be added, but `candidates` has what the word may be */
} TabResult;

/* Completes the word at the cursor as far as its candidates agree. `candidates`, empty before, is to be freed. */
TabResult line_complete(KshellLine *line, TextList *candidates);

#endif
