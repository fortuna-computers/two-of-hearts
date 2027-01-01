/* The editor: a text in memory, its keys and its screen. It knows nothing of files. Not after a crash. */
#ifndef KSHELL_EDITOR_H
#define KSHELL_EDITOR_H

#include <stdbool.h>
#include <stddef.h>

#include "key.h"
#include "line.h"

#define EDITOR_LONGEST (1024 * 1024)

typedef enum { EDITOR_GOES_ON, EDITOR_SAVE, EDITOR_LEAVE } EditorWish;

typedef struct {
    const char *name;         /* for the last row */
    char *text;               /* UTF-8, on the heap; no zero at the end */
    size_t size, capacity;
    size_t cursor;            /* a byte, where a character begins; never inside a "\r\n" */
    unsigned line, lines;     /* of the cursor, from 1; all */
    unsigned column;          /* of the cursor in its line, from 0, with tabs as they show */
    unsigned wanted_column;   /* for Up and Down */
    size_t top;               /* where the first line that shows begins */
    unsigned top_line;        /* its number */
    unsigned left;            /* the first column that shows */
    unsigned columns, rows;   /* of the whole screen */
    bool changed, read_only;
    enum { EDITOR_TYPING, EDITOR_SEARCHING, EDITOR_ASKING } mode;
    KshellLine search;
    char *cut;                /* what Ctrl-K took */
    size_t cut_size, cut_capacity;
    bool cutting;             /* the last key was Ctrl-K: the next one adds */
    char message[80];         /* until the next key */
    /* Since the last editor_show, which showed from shown_top and shown_left: */
    bool all_changed;
    unsigned changed_line;    /* the only one that did, or 0 */
    size_t shown_top;
    unsigned shown_left;
} Editor;

/* text, from mem_alloc or NULL, is the editor's from here on. name must stay. rows and columns are
 * the whole screen's. */
void editor_open(Editor *e, const char *name, char *text, size_t size, unsigned columns,
                 unsigned rows);
void editor_close(Editor *e);

/* The screen has another size now, or is empty. */
void editor_resize(Editor *e, unsigned columns, unsigned rows);

/* What the key asks of the caller: to save the text (and set changed to false), or to leave. */
EditorWish editor_key(Editor *e, KshellKey key);

/* The last one, if there aren't so many. */
void editor_go_to_line(Editor *e, unsigned line);

/* Only what changed since the last time. */
void editor_show(Editor *e);

#endif
