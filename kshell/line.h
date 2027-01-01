/* The line being typed, and the earlier ones. The program `shell` is built with it too. */
#ifndef KSHELL_LINE_H
#define KSHELL_LINE_H

#include <stdbool.h>
#include <stddef.h>

#include "key.h"
#include "view.h"

/* The program `shell` gives these two when it is compiled. */
#ifndef LINE_BYTES
#include "platform_limits.h"
#define LINE_BYTES 255
#endif

typedef struct {
    char text[LINE_BYTES + 1]; /* ends in a zero */
    size_t size, cursor;
    size_t first; /* the first byte that shows, when the line is wider than the screen */
    bool hidden;  /* each character shows as "*": a password */
} KshellLine;

/* The line isn't hidden after it. */
void line_set(KshellLine *line, const char *text);

/* At the cursor. False, and nothing changes, if it doesn't fit. */
bool line_insert(KshellLine *line, const char *text, size_t size);

/* The same, in place of what is from there to the cursor. */
bool line_replace(KshellLine *line, size_t from, const char *text, size_t size);

/* True if the text changed. */
bool line_key(KshellLine *line, KshellKey key);

/* The part that shows in a width over 0: from first up to *end. Returns the cursor's column,
 * which is less than width. */
unsigned line_visible(KshellLine *line, unsigned width, size_t *end);

/* Shows it in the present line of the screen, after a prompt. */
void line_show(KshellLine *line, KshellColor color, const char *prompt);

/* The same, when the line of the screen has only the prompt, of this many columns. */
void line_show_after(KshellLine *line, unsigned before);

typedef struct {
    char lines[KSHELL_HISTORY_LINES][LINE_BYTES + 1];
    unsigned newest, count;
    unsigned browsing; /* 1: the newest one is in the line; 0: none */
    char draft[LINE_BYTES + 1]; /* what was being typed before browsing */
} KshellHistory;

/* Not empty lines, nor one like the newest. */
void history_add(KshellHistory *h, const char *text);
void history_up(KshellHistory *h, KshellLine *line);
void history_down(KshellHistory *h, KshellLine *line);

/* The line changed: it is a new one, wherever it came from. */
void history_changed(KshellHistory *h);

#endif
