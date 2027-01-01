/* Between the files of library/terminal/. */
#ifndef TERMINAL_INSIDE_H
#define TERMINAL_INSIDE_H

#include <vterm.h>

#include "terminal.h"

/* keys.c: what this key sends, through vterm's output. */
void keys_send(VTerm *vterm, const B2hKeyEvent *event);
VTermModifier keys_modifiers(unsigned held);

/* mouse.c: what this event sends, with the pointer there. false: the program didn't ask for the mouse. */
bool mouse_send(VTerm *vterm, int column, int row, const TerminalMouse *event);

/* colors.c: the nearest of xterm's 256 that are the same everywhere, 16 to 255. */
uint8_t colors_nearest(uint8_t red, uint8_t green, uint8_t blue);

/* resized.c: after vterm_set_size, puts right what it leaves outside of the new size. */
void resized_repair(VTerm *vterm);

/* ---- history.c ---- */

enum { HISTORY_LINES = 1000 };

typedef struct {
    uint16_t character; /* 0: the second half of a wide one */
    uint8_t ink, paper;
} HistoryCell;

typedef struct {
    int columns; /* without the empty ones at the end */
    HistoryCell cells[];
} HistoryLine;

/* Empty when it is all zeros. */
typedef struct {
    HistoryLine *lines[HISTORY_LINES];
    int oldest, count;
} History;

/* A new line, for the caller to fill. Without room or memory the oldest go. NULL: not even then. */
HistoryLine *history_add(History *history, int columns);

/* From 0, the oldest, to count - 1. */
const HistoryLine *history_line(History *history, int index);

void history_remove_newest(History *history); /* there must be one */
void history_clear(History *history);

#endif
