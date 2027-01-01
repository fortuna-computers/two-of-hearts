/* The mode that shows a text longer than the screen. */
#ifndef KSHELL_LESS_H
#define KSHELL_LESS_H

#include <stdbool.h>
#include <stddef.h>

#include "key.h"
#include "line.h"

typedef struct {
    const char *text; /* with colors */
    size_t size;
    unsigned columns, page; /* page: the rows of text on the screen */
    unsigned top, total;    /* in rows */
    size_t found, found_end; /* what the last search found; equal: nothing */
    bool typing;             /* what to search for */
    KshellLine search;
    const char *message; /* or NULL */
} Less;

/* rows and columns are the whole screen's. */
void less_open(Less *less, const char *text, size_t size, unsigned columns, unsigned rows,
               bool at_end);

/* The screen has another size now. What was at the top stays there, if it can. */
void less_resize(Less *less, unsigned columns, unsigned rows);

/* False if the key leaves. */
bool less_key(Less *less, KshellKey key);

void less_show(Less *less);

#endif
